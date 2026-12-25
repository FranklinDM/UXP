/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#ifndef _SummaryTypes_H_
#define _SummaryTypes_H_

#include "mozilla/MemoryReporting.h"
#include "nsClassHashtable.h"
#include "nsDataHashtable.h"
#include "nsHashKeys.h"
#include "nsStringGlue.h"
#include "nsTArray.h"
#include "nscore.h"

#include <stdint.h>

// Magic header line identifying the mail summary file format.
static constexpr char kSummaryFileMagic[] = "# Netscape folder cache\r\n";
static constexpr size_t kSummaryFileMagicLen = sizeof(kSummaryFileMagic) - 1;
static constexpr uint32_t kSummaryFileVersion = 7;

// Sanity bounds to protect against truncated or corrupt summary files.
static constexpr uint32_t kSummaryMaxStringLen = 16 * 1024 * 1024;
static constexpr uint32_t kSummaryMaxTableCount = 10 * 1024 * 1024;
static constexpr uint32_t kSummaryMaxPropsPerBag = 4096;

// Sparse string-to-string property bag backing summary file entries.
class SummaryPropertyBag
{
public:
  SummaryPropertyBag() {}
  SummaryPropertyBag(SummaryPropertyBag&& aOther) = default;
  SummaryPropertyBag& operator=(SummaryPropertyBag&& aOther) = default;
  SummaryPropertyBag(const SummaryPropertyBag&) = delete;
  SummaryPropertyBag& operator=(const SummaryPropertyBag&) = delete;
  ~SummaryPropertyBag() {}

  void CopyFrom(const SummaryPropertyBag& aOther);

  void Clear() { mProps.Clear(); }
  uint32_t Count() const { return mProps.Count(); }
  bool IsEmpty() const { return mProps.Count() == 0; }

  bool Has(const char* aName) const;
  void Remove(const char* aName);

  void SetString(const char* aName, const nsACString& aValue);
  void SetString(const nsACString& aName, const nsACString& aValue);
  void SetUInt32(const char* aName, uint32_t aValue);
  void SetUInt32(const nsACString& aName, uint32_t aValue);
  void SetInt32(const char* aName, int32_t aValue);
  void SetInt32(const nsACString& aName, int32_t aValue);
  void SetUInt64(const char* aName, uint64_t aValue);
  void SetUInt64(const nsACString& aName, uint64_t aValue);
  void SetInt64(const char* aName, int64_t aValue);
  void SetInt64(const nsACString& aName, int64_t aValue);

  nsresult GetString(const char* aName, nsACString& aResult) const;
  nsresult GetString(const nsACString& aName, nsACString& aResult) const;
  nsresult GetUInt32(const char* aName, uint32_t* aResult, uint32_t aDefault = 0) const;
  nsresult GetInt32(const char* aName, int32_t* aResult, int32_t aDefault = 0) const;
  nsresult GetUInt64(const char* aName, uint64_t* aResult, uint64_t aDefault = 0) const;
  nsresult GetInt64(const char* aName, int64_t* aResult, int64_t aDefault = 0) const;

  void GetPropertyNames(nsTArray<nsCString>& aNames) const;

  typedef nsDataHashtable<nsCStringHashKey, nsCString> PropTable;
  const PropTable& Table() const { return mProps; }

  size_t SizeOfExcludingThis(mozilla::MallocSizeOf aMallocSizeOf) const;

private:
  PropTable mProps;
};

// Fixed-size header written immediately after MAGIC and VERSION.
// Reading only this block gives message counts and folder metadata without
// parsing the rest of the summary file.
struct SummaryHeader
{
  uint32_t mHeaderSize;
  uint64_t mFolderSize;
  uint64_t mFolderDate;
  uint32_t mNumMsgs;
  uint32_t mNumUnreadMsgs;
  uint32_t mPendingMsgs;
  uint32_t mPendingUnreadMsgs;
  uint64_t mDeletedBytes;
  uint32_t mFolderFlags;
  uint32_t mHighWaterKey;
  int32_t  mImapUidValidity;
  uint32_t mExpiredMark;
  int16_t  mHierDelim;
  uint16_t mReserved;
  uint32_t mFolderInfoOffset;
  uint32_t mStringTableOffset;
  uint32_t mMsgSectionOffset;
  uint32_t mThreadSectionOffset;

  SummaryHeader()
    : mHeaderSize(0), mFolderSize(0), mFolderDate(0),
      mNumMsgs(0), mNumUnreadMsgs(0),
      mPendingMsgs(0), mPendingUnreadMsgs(0), mDeletedBytes(0),
      mFolderFlags(0), mHighWaterKey(0), mImapUidValidity(0),
      mExpiredMark(0), mHierDelim(0), mReserved(0),
      mFolderInfoOffset(0), mStringTableOffset(0),
      mMsgSectionOffset(0), mThreadSectionOffset(0)
  {
  }
};

// Interned string table for summary file entries.
class SummaryStringTable
{
public:
  SummaryStringTable() {}

  uint32_t Intern(const nsACString& aStr);
  const nsCString& Get(uint32_t aIndex) const;
  uint32_t Count() const { return static_cast<uint32_t>(mStrings.Length()); }
  bool UseShortIndex() const { return mStrings.Length() <= 0xFFFF; }

  void AppendRaw(const nsACString& aStr) { mStrings.AppendElement(aStr); }
  void Clear()
  {
    mStrings.Clear();
    mIndex.Clear();
  }

  const nsTArray<nsCString>& Strings() const { return mStrings; }

private:
  nsTArray<nsCString> mStrings;
  nsDataHashtable<nsCStringHashKey, uint32_t> mIndex;
};

// Ref-counted entry holding direct typed fields for standard message/thread
// properties and a sparse bag only for custom or extension properties.
class SummaryEntry final
{
public:
  explicit SummaryEntry(uint32_t aKey = 0)
    : mKey(aKey),
      mThreadId(0xFFFFFFFF),
      mThreadParent(0xFFFFFFFF),
      mDateSec(0),
      mFlags(0),
      mSize(0),
      mOfflineSize(0),
      mLineCount(0),
      mStatusOffset(0xFFFFFFFF),
      mMsgOffset(UINT64_MAX),
      mPriority(0),
      mLabel(0)
  {
  }

  NS_INLINE_DECL_REFCOUNTING(SummaryEntry)

  uint32_t GetKey() const { return mKey; }
  void SetKey(uint32_t aKey) { mKey = aKey; }

  // Direct message fields (mirrors BerkeleyMessage layout).
  uint32_t mThreadId;
  uint32_t mThreadParent;
  uint32_t mDateSec;
  uint32_t mFlags;
  uint32_t mSize;
  uint32_t mOfflineSize;
  uint32_t mLineCount;
  uint32_t mStatusOffset;
  uint64_t mMsgOffset;
  uint32_t mPriority;
  uint32_t mLabel;

  nsCString mSubject;
  nsCString mSender;
  nsCString mRecipients;
  nsCString mCcList;
  nsCString mBccList;
  nsCString mMessageId;
  nsCString mReferences;
  nsCString mCharset;

  // Sparse bag for non-standard/custom properties only.
  SummaryPropertyBag& Props() { return mProps; }
  const SummaryPropertyBag& Props() const { return mProps; }

  void Clear()
  {
    mThreadId = 0xFFFFFFFF;
    mThreadParent = 0xFFFFFFFF;
    mDateSec = 0;
    mFlags = 0;
    mSize = 0;
    mOfflineSize = 0;
    mLineCount = 0;
    mStatusOffset = 0xFFFFFFFF;
    mMsgOffset = UINT64_MAX;
    mPriority = 0;
    mLabel = 0;
    mSubject.Truncate();
    mSender.Truncate();
    mRecipients.Truncate();
    mCcList.Truncate();
    mBccList.Truncate();
    mMessageId.Truncate();
    mReferences.Truncate();
    mCharset.Truncate();
    mProps.Clear();
  }

  void CopyFrom(const SummaryEntry& aOther)
  {
    mThreadId = aOther.mThreadId;
    mThreadParent = aOther.mThreadParent;
    mDateSec = aOther.mDateSec;
    mFlags = aOther.mFlags;
    mSize = aOther.mSize;
    mOfflineSize = aOther.mOfflineSize;
    mLineCount = aOther.mLineCount;
    mStatusOffset = aOther.mStatusOffset;
    mMsgOffset = aOther.mMsgOffset;
    mPriority = aOther.mPriority;
    mLabel = aOther.mLabel;
    mSubject = aOther.mSubject;
    mSender = aOther.mSender;
    mRecipients = aOther.mRecipients;
    mCcList = aOther.mCcList;
    mBccList = aOther.mBccList;
    mMessageId = aOther.mMessageId;
    mReferences = aOther.mReferences;
    mCharset = aOther.mCharset;
    mProps.CopyFrom(aOther.mProps);
  }

  size_t SizeOfExcludingThis(mozilla::MallocSizeOf aMallocSizeOf) const
  {
    return mSubject.SizeOfExcludingThisIfUnshared(aMallocSizeOf) +
           mSender.SizeOfExcludingThisIfUnshared(aMallocSizeOf) +
           mRecipients.SizeOfExcludingThisIfUnshared(aMallocSizeOf) +
           mCcList.SizeOfExcludingThisIfUnshared(aMallocSizeOf) +
           mBccList.SizeOfExcludingThisIfUnshared(aMallocSizeOf) +
           mMessageId.SizeOfExcludingThisIfUnshared(aMallocSizeOf) +
           mReferences.SizeOfExcludingThisIfUnshared(aMallocSizeOf) +
           mCharset.SizeOfExcludingThisIfUnshared(aMallocSizeOf) +
           mProps.SizeOfExcludingThis(aMallocSizeOf);
  }

private:
  ~SummaryEntry() {}

  uint32_t mKey;
  SummaryPropertyBag mProps;
};

// Ordered key-indexed list of summary entries.
class SummaryList final
{
public:
  SummaryList() {}

  NS_INLINE_DECL_REFCOUNTING(SummaryList)

  void Add(SummaryEntry* aRow);
  bool Remove(uint32_t aKey);
  bool Remove(SummaryEntry* aRow);
  bool HasKey(uint32_t aKey) const;
  SummaryEntry* GetEntry(uint32_t aKey) const;
  uint32_t GetCount() const { return static_cast<uint32_t>(mRows.Length()); }
  SummaryEntry* GetAt(uint32_t aIndex) const;
  int32_t IndexOfKey(uint32_t aKey) const;
  void Move(SummaryEntry* aRow, uint32_t aToIndex);
  void Clear();

  void SetMeta(SummaryEntry* aMetaRow) { mMetaRow = aMetaRow; }
  SummaryEntry* GetMeta() const { return mMetaRow; }

  const nsTArray<RefPtr<SummaryEntry>>& Rows() const { return mRows; }

private:
  ~SummaryList() {}

  nsTArray<RefPtr<SummaryEntry>> mRows;
  nsDataHashtable<nsUint32HashKey, uint32_t> mKeyToIndex;
  RefPtr<SummaryEntry> mMetaRow;
};

#endif // _SummaryTypes_H_
