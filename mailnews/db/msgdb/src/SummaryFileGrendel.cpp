/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "SummaryFile.h"
#include "mozilla/EndianUtils.h"
#include "nsIInputStream.h"
#include "nsIOutputStream.h"
#include "nsISafeOutputStream.h"
#include "nsNetUtil.h"
#include "nsStreamUtils.h"
#include "nsMsgBaseCID.h"
#include "msgCore.h"

#include <string.h>

using mozilla::BigEndian;

namespace {

static constexpr uint32_t kFixedHeaderBytes =
  4 + // mHeaderSize
  8 + // mFolderSize
  8 + // mFolderDate
  4 + // mNumMsgs
  4 + // mNumUnreadMsgs
  4 + // mPendingMsgs
  4 + // mPendingUnreadMsgs
  8 + // mDeletedBytes
  4 + // mFolderFlags
  4 + // mHighWaterKey
  4 + // mImapUidValidity
  4 + // mExpiredMark
  2 + // mHierDelim
  2 + // mReserved
  4 + // mFolderInfoOffset
  4 + // mStringTableOffset
  4 + // mMsgSectionOffset
  4;  // mThreadSectionOffset

class BufReader
{
public:
  BufReader(const uint8_t* aData, size_t aLen)
    : mData(aData), mLen(aLen), mPos(0)
  {
  }

  bool Seek(size_t aPos)
  {
    if (aPos > mLen) {
      return false;
    }
    mPos = aPos;
    return true;
  }

  size_t Remaining() const { return mLen - mPos; }

  bool ReadBytes(void* aOut, size_t aCount)
  {
    if (aCount > Remaining()) {
      return false;
    }
    memcpy(aOut, mData + mPos, aCount);
    mPos += aCount;
    return true;
  }

  bool ReadU8(uint8_t& aOut)
  {
    if (Remaining() < 1) {
      return false;
    }
    aOut = mData[mPos++];
    return true;
  }

  bool ReadU16(uint16_t& aOut)
  {
    if (Remaining() < 2) {
      return false;
    }
    aOut = BigEndian::readUint16(mData + mPos);
    mPos += 2;
    return true;
  }

  bool ReadU32(uint32_t& aOut)
  {
    if (Remaining() < 4) {
      return false;
    }
    aOut = BigEndian::readUint32(mData + mPos);
    mPos += 4;
    return true;
  }

  bool ReadU64(uint64_t& aOut)
  {
    if (Remaining() < 8) {
      return false;
    }
    aOut = BigEndian::readUint64(mData + mPos);
    mPos += 8;
    return true;
  }

  bool ReadCString(nsACString& aOut)
  {
    uint32_t len = 0;
    if (!ReadU32(len) || len > kSummaryMaxStringLen || len > Remaining()) {
      return false;
    }
    if (len == 0) {
      aOut.Truncate();
      return true;
    }
    aOut.Assign(reinterpret_cast<const char*>(mData + mPos), len);
    mPos += len;
    return true;
  }

  bool ReadIndex(bool aShort, uint32_t& aOut)
  {
    if (aShort) {
      uint16_t s = 0;
      if (!ReadU16(s)) {
        return false;
      }
      aOut = s;
      return true;
    }
    return ReadU32(aOut);
  }

private:
  const uint8_t* mData;
  size_t mLen;
  size_t mPos;
};

class BufWriter
{
public:
  size_t Pos() const { return mBuf.Length(); }
  const uint8_t* Data() const { return mBuf.Elements(); }
  size_t Length() const { return mBuf.Length(); }

  void WriteBytes(const void* aData, size_t aCount)
  {
    if (aCount > 0) {
      mBuf.AppendElements(static_cast<const uint8_t*>(aData), aCount);
    }
  }

  void WriteU8(uint8_t aVal) { mBuf.AppendElement(aVal); }

  void WriteU16(uint16_t aVal)
  {
    uint8_t b[2];
    BigEndian::writeUint16(b, aVal);
    WriteBytes(b, 2);
  }

  void WriteU32(uint32_t aVal)
  {
    uint8_t b[4];
    BigEndian::writeUint32(b, aVal);
    WriteBytes(b, 4);
  }

  void WriteU64(uint64_t aVal)
  {
    uint8_t b[8];
    BigEndian::writeUint64(b, aVal);
    WriteBytes(b, 8);
  }

  void PatchU32(size_t aOffset, uint32_t aVal)
  {
    if (aOffset + 4 <= mBuf.Length()) {
      BigEndian::writeUint32(mBuf.Elements() + aOffset, aVal);
    }
  }

  void WriteCString(const nsACString& aStr)
  {
    uint32_t len = static_cast<uint32_t>(aStr.Length());
    WriteU32(len);
    if (len > 0) {
      WriteBytes(aStr.BeginReading(), len);
    }
  }

  void WriteIndex(bool aShort, uint32_t aIdx)
  {
    if (aShort) {
      WriteU16(static_cast<uint16_t>(aIdx));
    } else {
      WriteU32(aIdx);
    }
  }

private:
  nsTArray<uint8_t> mBuf;
};

static bool ReadHeader(BufReader& r, SummaryHeader& h)
{
  char magic[kSummaryFileMagicLen];
  if (!r.ReadBytes(magic, kSummaryFileMagicLen)) {
    return false;
  }
  if (memcmp(magic, kSummaryFileMagic, kSummaryFileMagicLen) != 0) {
    return false;
  }
  uint32_t version = 0;
  if (!r.ReadU32(version) || version != kSummaryFileVersion) {
    return false;
  }
  uint32_t uidValidity = 0;
  uint16_t hierDelim = 0;
  if (!r.ReadU32(h.mHeaderSize) || h.mHeaderSize < kFixedHeaderBytes) {
    return false;
  }
  if (!r.ReadU64(h.mFolderSize) ||
      !r.ReadU64(h.mFolderDate) ||
      !r.ReadU32(h.mNumMsgs) ||
      !r.ReadU32(h.mNumUnreadMsgs) ||
      !r.ReadU32(h.mPendingMsgs) ||
      !r.ReadU32(h.mPendingUnreadMsgs) ||
      !r.ReadU64(h.mDeletedBytes) ||
      !r.ReadU32(h.mFolderFlags) ||
      !r.ReadU32(h.mHighWaterKey) ||
      !r.ReadU32(uidValidity) ||
      !r.ReadU32(h.mExpiredMark) ||
      !r.ReadU16(hierDelim) ||
      !r.ReadU16(h.mReserved) ||
      !r.ReadU32(h.mFolderInfoOffset) ||
      !r.ReadU32(h.mStringTableOffset) ||
      !r.ReadU32(h.mMsgSectionOffset) ||
      !r.ReadU32(h.mThreadSectionOffset)) {
    return false;
  }
  h.mImapUidValidity = static_cast<int32_t>(uidValidity);
  h.mHierDelim = static_cast<int16_t>(hierDelim);
  return true;
}

static bool ReadPropertyBag(BufReader& r, SummaryPropertyBag& bag)
{
  bag.Clear();
  uint32_t count = 0;
  if (!r.ReadU32(count) || count > kSummaryMaxPropsPerBag) {
    return false;
  }
  for (uint32_t i = 0; i < count; i++) {
    nsCString name;
    nsCString val;
    if (!r.ReadCString(name) || !r.ReadCString(val)) {
      return false;
    }
    bag.SetString(name, val);
  }
  return true;
}

static void WritePropertyBag(BufWriter& w, const SummaryPropertyBag& bag)
{
  w.WriteU32(bag.Count());
  for (auto iter = bag.Table().ConstIter(); !iter.Done(); iter.Next()) {
    w.WriteCString(iter.Key());
    w.WriteCString(iter.Data());
  }
}

static nsresult ReadEntireFile(nsIFile* aFile, nsCString& aOut)
{
  nsCOMPtr<nsIInputStream> inStream;
  nsresult rv = NS_NewLocalFileInputStream(getter_AddRefs(inStream), aFile);
  if (NS_FAILED(rv)) {
    return rv;
  }
  return NS_ConsumeStream(inStream, UINT32_MAX, aOut);
}

} // anonymous namespace

// static
nsresult SummaryFile::ReadHeaderOnly(nsIFile* aSummaryFile,
                                     SummaryHeader& aHeader,
                                     SummaryPropertyBag* aFolderInfo)
{
  NS_ENSURE_ARG_POINTER(aSummaryFile);

  nsCOMPtr<nsIInputStream> inStream;
  nsresult rv = NS_NewLocalFileInputStream(getter_AddRefs(inStream), aSummaryFile);
  if (NS_FAILED(rv)) {
    return rv;
  }

  constexpr uint32_t kHeaderPrefixBytes = kSummaryFileMagicLen + 4 + kFixedHeaderBytes;
  uint8_t buf[kHeaderPrefixBytes];
  uint32_t totalRead = 0;
  while (totalRead < kHeaderPrefixBytes) {
    uint32_t n = 0;
    rv = inStream->Read(reinterpret_cast<char*>(buf + totalRead),
                        kHeaderPrefixBytes - totalRead, &n);
    if (NS_FAILED(rv) || n == 0) {
      return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
    }
    totalRead += n;
  }
  BufReader hr(buf, totalRead);
  if (!ReadHeader(hr, aHeader)) {
    return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
  }

  if (!aFolderInfo) {
    return NS_OK;
  }

  if (aHeader.mFolderInfoOffset < kHeaderPrefixBytes ||
      aHeader.mStringTableOffset < aHeader.mFolderInfoOffset ||
      aHeader.mStringTableOffset - aHeader.mFolderInfoOffset > kSummaryMaxStringLen) {
    return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
  }

  const uint32_t toRead = aHeader.mStringTableOffset - kHeaderPrefixBytes;
  nsTArray<uint8_t> tail;
  if (!tail.SetLength(toRead, mozilla::fallible)) {
    return NS_ERROR_OUT_OF_MEMORY;
  }
  uint32_t tailRead = 0;
  while (tailRead < toRead) {
    uint32_t n = 0;
    rv = inStream->Read(reinterpret_cast<char*>(tail.Elements() + tailRead),
                        toRead - tailRead, &n);
    if (NS_FAILED(rv) || n == 0) {
      return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
    }
    tailRead += n;
  }

  const size_t relOffset = aHeader.mFolderInfoOffset - kHeaderPrefixBytes;
  BufReader br(tail.Elements() + relOffset, tailRead - relOffset);
  return ReadPropertyBag(br, *aFolderInfo)
           ? NS_OK
           : NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
}

// static
nsresult SummaryFile::ReadFile(
  nsIFile* aSummaryFile,
  SummaryHeader& aHeader,
  SummaryPropertyBag& aFolderInfo,
  SummaryList* aHeaders,
  SummaryList* aThreadsList,
  nsRefPtrHashtable<nsUint32HashKey, SummaryList>& aThreadEntries)
{
  NS_ENSURE_ARG_POINTER(aSummaryFile);
  NS_ENSURE_ARG_POINTER(aHeaders);
  NS_ENSURE_ARG_POINTER(aThreadsList);

  nsCString raw;
  nsresult rv = ReadEntireFile(aSummaryFile, raw);
  if (NS_FAILED(rv)) {
    return rv;
  }

  BufReader r(reinterpret_cast<const uint8_t*>(raw.BeginReading()), raw.Length());
  if (!ReadHeader(r, aHeader)) {
    return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
  }

  const SummaryHeader& h = aHeader;

  if (!r.Seek(h.mFolderInfoOffset) || !ReadPropertyBag(r, aFolderInfo)) {
    return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
  }

  // STRING_TABLE
  SummaryStringTable strTable;
  uint32_t strCount = 0;
  if (!r.Seek(h.mStringTableOffset) || !r.ReadU32(strCount) || strCount > kSummaryMaxTableCount) {
    return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
  }
  for (uint32_t i = 0; i < strCount; i++) {
    nsCString s;
    if (!r.ReadCString(s)) {
      return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
    }
    strTable.AppendRaw(s);
  }
  const bool shortStr = strTable.UseShortIndex();

  // MSG_SECTION
  uint32_t msgCount = 0;
  if (!r.Seek(h.mMsgSectionOffset) || !r.ReadU32(msgCount) || msgCount > kSummaryMaxTableCount) {
    return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
  }
  for (uint32_t i = 0; i < msgCount; i++) {
    uint32_t key = 0;
    uint32_t threadId = 0;
    uint32_t threadParent = 0;
    uint32_t authorIdx = 0;
    uint32_t recipIdx = 0;
    uint32_t subjIdx = 0;
    uint32_t msgIdIdx = 0;
    uint32_t refsIdx = 0;
    uint32_t ccIdx = 0;
    uint32_t bccIdx = 0;
    uint32_t charsetIdx = 0;
    uint32_t dateSec = 0;
    uint32_t flags = 0;
    uint32_t size = 0;
    uint32_t offlineSize = 0;
    uint32_t lineCount = 0;
    uint32_t statusOffset = 0;
    uint64_t msgOffset = UINT64_MAX;
    uint8_t priority = 0;
    uint32_t label = 0;

    if (!r.ReadU32(key) ||
        !r.ReadU32(threadId) ||
        !r.ReadU32(threadParent) ||
        !r.ReadIndex(shortStr, authorIdx) ||
        !r.ReadIndex(shortStr, recipIdx) ||
        !r.ReadIndex(shortStr, subjIdx) ||
        !r.ReadIndex(shortStr, msgIdIdx) ||
        !r.ReadIndex(shortStr, refsIdx) ||
        !r.ReadIndex(shortStr, ccIdx) ||
        !r.ReadIndex(shortStr, bccIdx) ||
        !r.ReadIndex(shortStr, charsetIdx) ||
        !r.ReadU32(dateSec) ||
        !r.ReadU32(flags) ||
        !r.ReadU32(size) ||
        !r.ReadU32(offlineSize) ||
        !r.ReadU32(lineCount) ||
        !r.ReadU32(statusOffset) ||
        !r.ReadU64(msgOffset) ||
        !r.ReadU8(priority) ||
        !r.ReadU32(label)) {
      return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
    }

    RefPtr<SummaryEntry> entry = new SummaryEntry(key);
    entry->mThreadId = threadId;
    entry->mThreadParent = threadParent;
    entry->mSender = strTable.Get(authorIdx);
    entry->mRecipients = strTable.Get(recipIdx);
    entry->mSubject = strTable.Get(subjIdx);
    entry->mMessageId = strTable.Get(msgIdIdx);
    entry->mReferences = strTable.Get(refsIdx);
    entry->mCcList = strTable.Get(ccIdx);
    entry->mBccList = strTable.Get(bccIdx);
    entry->mCharset = strTable.Get(charsetIdx);
    entry->mDateSec = dateSec;
    entry->mFlags = flags;
    entry->mSize = size;
    entry->mOfflineSize = offlineSize;
    entry->mLineCount = lineCount;
    entry->mStatusOffset = statusOffset;
    entry->mMsgOffset = msgOffset;
    entry->mPriority = priority;
    entry->mLabel = label;

    if (!ReadPropertyBag(r, entry->Props())) {
      return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
    }
    aHeaders->Add(entry);
  }

  // THREAD_SECTION
  uint32_t threadCount = 0;
  if (!r.Seek(h.mThreadSectionOffset) || !r.ReadU32(threadCount) || threadCount > kSummaryMaxTableCount) {
    return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
  }
  for (uint32_t i = 0; i < threadCount; i++) {
    uint32_t threadKey = 0;
    uint32_t memberCount = 0;
    if (!r.ReadU32(threadKey) ||
        !r.ReadU32(memberCount) ||
        memberCount > kSummaryMaxTableCount) {
      return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
    }

    RefPtr<SummaryList> tbl = new SummaryList();
    RefPtr<SummaryEntry> meta = new SummaryEntry(threadKey);
    nsTArray<uint32_t> memberKeys;
    memberKeys.SetCapacity(memberCount);
    for (uint32_t j = 0; j < memberCount; j++) {
      uint32_t mk = 0;
      if (!r.ReadU32(mk)) {
        return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
      }
      memberKeys.AppendElement(mk);
    }
    if (!ReadPropertyBag(r, meta->Props())) {
      return NS_MSG_ERROR_FOLDER_SUMMARY_OUT_OF_DATE;
    }
    tbl->SetMeta(meta);
    for (size_t j = 0; j < memberKeys.Length(); j++) {
      SummaryEntry* msgRow = aHeaders->GetEntry(memberKeys[j]);
      if (msgRow) {
        tbl->Add(msgRow);
      }
    }
    aThreadEntries.Put(threadKey, tbl);
    aThreadsList->Add(meta);
  }

  return NS_OK;
}

// static
nsresult SummaryFile::WriteFile(
  nsIFile* aSummaryFile,
  const SummaryHeader& aHeader,
  const SummaryPropertyBag& aFolderInfo,
  const SummaryList* aHeaders,
  const nsRefPtrHashtable<nsUint32HashKey, SummaryList>& aThreadEntries)
{
  NS_ENSURE_ARG_POINTER(aSummaryFile);

  SummaryStringTable strTable;

  struct InternedMsg
  {
    SummaryEntry* entry;
    uint32_t authorIdx;
    uint32_t recipIdx;
    uint32_t subjIdx;
    uint32_t msgIdIdx;
    uint32_t refsIdx;
    uint32_t ccIdx;
    uint32_t bccIdx;
    uint32_t charsetIdx;
  };
  nsTArray<InternedMsg> interned;

  if (aHeaders) {
    const uint32_t count = aHeaders->GetCount();
    interned.SetCapacity(count);
    for (uint32_t i = 0; i < count; i++) {
      SummaryEntry* e = aHeaders->GetAt(i);
      if (!e) {
        continue;
      }
      InternedMsg im;
      im.entry = e;
      im.authorIdx = strTable.Intern(e->mSender);
      im.recipIdx = strTable.Intern(e->mRecipients);
      im.subjIdx = strTable.Intern(e->mSubject);
      im.msgIdIdx = strTable.Intern(e->mMessageId);
      im.refsIdx = strTable.Intern(e->mReferences);
      im.ccIdx = strTable.Intern(e->mCcList);
      im.bccIdx = strTable.Intern(e->mBccList);
      im.charsetIdx = strTable.Intern(e->mCharset);
      interned.AppendElement(im);
    }
  }

  const bool shortStr = strTable.UseShortIndex();

  BufWriter w;
  w.WriteBytes(kSummaryFileMagic, kSummaryFileMagicLen);
  w.WriteU32(kSummaryFileVersion);

  const size_t headerStart = w.Pos();
  const SummaryHeader& h = aHeader;

  w.WriteU32(kFixedHeaderBytes);
  w.WriteU64(h.mFolderSize);
  w.WriteU64(h.mFolderDate);
  w.WriteU32(h.mNumMsgs);
  w.WriteU32(h.mNumUnreadMsgs);
  w.WriteU32(h.mPendingMsgs);
  w.WriteU32(h.mPendingUnreadMsgs);
  w.WriteU64(h.mDeletedBytes);
  w.WriteU32(h.mFolderFlags);
  w.WriteU32(h.mHighWaterKey);
  w.WriteU32(static_cast<uint32_t>(h.mImapUidValidity));
  w.WriteU32(h.mExpiredMark);
  w.WriteU16(static_cast<uint16_t>(h.mHierDelim));
  w.WriteU16(0); // reserved

  const size_t offFolderInfo = w.Pos();  w.WriteU32(0);
  const size_t offStringTbl  = w.Pos();  w.WriteU32(0);
  const size_t offMsgSec     = w.Pos();  w.WriteU32(0);
  const size_t offThreadSec  = w.Pos();  w.WriteU32(0);
  MOZ_ASSERT(w.Pos() - headerStart == kFixedHeaderBytes);

  // FOLDER_INFO
  w.PatchU32(offFolderInfo, static_cast<uint32_t>(w.Pos()));
  WritePropertyBag(w, aFolderInfo);

  // STRING_TABLE
  w.PatchU32(offStringTbl, static_cast<uint32_t>(w.Pos()));
  w.WriteU32(strTable.Count());
  for (uint32_t i = 0; i < strTable.Count(); i++) {
    w.WriteCString(strTable.Get(i));
  }

  // MSG_SECTION
  w.PatchU32(offMsgSec, static_cast<uint32_t>(w.Pos()));
  w.WriteU32(static_cast<uint32_t>(interned.Length()));
  for (size_t i = 0; i < interned.Length(); i++) {
    const InternedMsg& im = interned[i];
    const SummaryEntry* e = im.entry;
    w.WriteU32(e->GetKey());
    w.WriteU32(e->mThreadId);
    w.WriteU32(e->mThreadParent);
    w.WriteIndex(shortStr, im.authorIdx);
    w.WriteIndex(shortStr, im.recipIdx);
    w.WriteIndex(shortStr, im.subjIdx);
    w.WriteIndex(shortStr, im.msgIdIdx);
    w.WriteIndex(shortStr, im.refsIdx);
    w.WriteIndex(shortStr, im.ccIdx);
    w.WriteIndex(shortStr, im.bccIdx);
    w.WriteIndex(shortStr, im.charsetIdx);
    w.WriteU32(e->mDateSec);
    w.WriteU32(e->mFlags);
    w.WriteU32(e->mSize);
    w.WriteU32(e->mOfflineSize);
    w.WriteU32(e->mLineCount);
    w.WriteU32(e->mStatusOffset);
    w.WriteU64(e->mMsgOffset);
    w.WriteU8(static_cast<uint8_t>(e->mPriority));
    w.WriteU32(e->mLabel);
    WritePropertyBag(w, e->Props());
  }

  // THREAD_SECTION
  w.PatchU32(offThreadSec, static_cast<uint32_t>(w.Pos()));
  uint32_t threadCount = 0;
  for (auto iter = aThreadEntries.ConstIter(); !iter.Done(); iter.Next()) {
    SummaryList* tbl = iter.Data();
    if (tbl && tbl->GetCount() > 0) {
      threadCount++;
    }
  }
  w.WriteU32(threadCount);
  for (auto iter = aThreadEntries.ConstIter(); !iter.Done(); iter.Next()) {
    SummaryList* tbl = iter.Data();
    if (!tbl || tbl->GetCount() == 0) {
      continue;
    }
    w.WriteU32(iter.Key());
    uint32_t mc = tbl->GetCount();
    w.WriteU32(mc);
    for (uint32_t j = 0; j < mc; j++) {
      SummaryEntry* mr = tbl->GetAt(j);
      w.WriteU32(mr ? mr->GetKey() : 0);
    }
    SummaryEntry* meta = tbl->GetMeta();
    if (meta) {
      WritePropertyBag(w, meta->Props());
    } else {
      w.WriteU32(0);
    }
  }

  nsCOMPtr<nsIOutputStream> outStream;
  nsresult rv = NS_NewSafeLocalFileOutputStream(
    getter_AddRefs(outStream), aSummaryFile,
    PR_CREATE_FILE | PR_TRUNCATE | PR_WRONLY);
  NS_ENSURE_SUCCESS(rv, rv);

  const char* ptr = reinterpret_cast<const char*>(w.Data());
  uint32_t remaining = static_cast<uint32_t>(w.Length());
  while (remaining > 0) {
    uint32_t written = 0;
    rv = outStream->Write(ptr, remaining, &written);
    NS_ENSURE_SUCCESS(rv, rv);
    remaining -= written;
    ptr += written;
  }

  nsCOMPtr<nsISafeOutputStream> safeStream = do_QueryInterface(outStream);
  MOZ_ASSERT(safeStream);
  return safeStream->Finish();
}
