/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "msgCore.h"
#include "mozilla/mailnews/MimeHeaderParser.h"
#include "nsMsgHdr.h"
#include "nsMsgDatabase.h"
#include "nsMsgUtils.h"
#include "nsIMsgThread.h"
#include "nsMsgMimeCID.h"
#include "mozilla/Attributes.h"

using namespace mozilla::mailnews;

NS_IMPL_ISUPPORTS(nsMsgHdr, nsIMsgDBHdr)

#define CACHED_VALUES_INITED 0x2
#define REFERENCES_INITED 0x4
#define THREAD_PARENT_INITED 0x8

nsMsgHdr::nsMsgHdr(nsMsgDatabase *db, SummaryEntry *dbRow)
{
  m_summary = db;
  Init();
  m_entry = dbRow;
  if (m_summary) {
    m_summary->AddRef();
    if (dbRow) {
      m_messageKey = dbRow->GetKey();
      m_summary->AddHdrToUseCache((nsIMsgDBHdr *) this, m_messageKey);
    }
  }
}


void nsMsgHdr::Init()
{
  m_initedValues = 0;
  m_statusOffset = 0xffffffff;
  m_messageKey = nsMsgKey_None;
  m_messageSize = 0;
  m_date = 0;
  m_flags = 0;
  m_entry = nullptr;
  m_threadId = nsMsgKey_None;
  m_threadParent = nsMsgKey_None;
}

nsresult nsMsgHdr::InitCachedValues()
{
  if (!m_summary || !m_entry) {
    return NS_ERROR_NULL_POINTER;
  }

  if (!(m_initedValues & CACHED_VALUES_INITED)) {
    m_messageKey = m_entry->GetKey();
    m_messageSize = m_entry->mSize;
    Seconds2PRTime(m_entry->mDateSec, &m_date);
    m_threadId = m_entry->mThreadId;
    m_initedValues |= CACHED_VALUES_INITED;
  }
  return NS_OK;
}

nsMsgHdr::~nsMsgHdr()
{
  if (m_entry) {
    m_entry = nullptr;
    if (m_summary) {
      m_summary->RemoveHdrFromUseCache((nsIMsgDBHdr *) this, m_messageKey);
    }
  }
  NS_IF_RELEASE(m_summary);
}

NS_IMETHODIMP nsMsgHdr::GetMessageKey(nsMsgKey *result)
{
  if (m_messageKey == nsMsgKey_None && m_entry) {
    m_messageKey = m_entry->GetKey();
  }
  *result = m_messageKey;
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetThreadId(nsMsgKey *result)
{

  if (!(m_initedValues & CACHED_VALUES_INITED))
    InitCachedValues();

  if (result)
  {
    *result = m_threadId;
    return NS_OK;
  }
  return NS_ERROR_NULL_POINTER;
}

NS_IMETHODIMP nsMsgHdr::SetThreadId(nsMsgKey inKey)
{
  m_threadId = inKey;
  if (m_entry) {
    m_entry->mThreadId = inKey;
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetMessageKey(nsMsgKey value)
{
  m_messageKey = value;
  return NS_OK;
}

nsresult nsMsgHdr::GetRawFlags(uint32_t *result)
{
  *result = m_entry ? m_entry->mFlags : m_flags;
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetFlags(uint32_t *result)
{
  uint32_t flags = m_entry ? m_entry->mFlags : m_flags;
  if (m_summary) {
    *result = m_summary->GetStatusFlags(this, flags);
  } else {
    *result = flags;
  }
#ifdef DEBUG_bienvenu
  NS_ASSERTION(! (*result & (nsMsgMessageFlags::Elided)), "shouldn't be set in db");
#endif
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetFlags(uint32_t flags)
{
#ifdef DEBUG_bienvenu
  NS_ASSERTION(! (flags & (nsMsgMessageFlags::Elided)), "shouldn't set this flag on db");
#endif
  m_flags = flags;
  if (m_entry) {
    m_entry->mFlags = m_flags & ~nsMsgMessageFlags::New;
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::OrFlags(uint32_t flags, uint32_t *result)
{
  uint32_t cur = m_entry ? m_entry->mFlags : m_flags;
  if ((cur & flags) != flags) {
    SetFlags(cur | flags);
    cur |= flags;
  }
  *result = cur;
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::AndFlags(uint32_t flags, uint32_t *result)
{
  uint32_t cur = m_entry ? m_entry->mFlags : m_flags;
  if ((cur & flags) != cur) {
    SetFlags(cur & flags);
    cur &= flags;
  }
  *result = cur;
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::MarkHasAttachments(bool bHasAttachments)
{
  nsresult rv = NS_OK;

  if(m_summary)
  {
    nsMsgKey key;
    rv = GetMessageKey(&key);
    if(NS_SUCCEEDED(rv))
      rv = m_summary->MarkHasAttachments(key, bHasAttachments, nullptr);
  }
  return rv;
}

NS_IMETHODIMP nsMsgHdr::MarkRead(bool bRead)
{
  nsresult rv = NS_OK;

  if(m_summary)
  {
    nsMsgKey key;
    rv = GetMessageKey(&key);
    if(NS_SUCCEEDED(rv))
      rv = m_summary->MarkRead(key, bRead, nullptr);
  }
  return rv;
}

NS_IMETHODIMP nsMsgHdr::MarkFlagged(bool bFlagged)
{
  nsresult rv = NS_OK;

  if(m_summary)
  {
    nsMsgKey key;
    rv = GetMessageKey(&key);
    if(NS_SUCCEEDED(rv))
      rv = m_summary->MarkMarked(key, bFlagged, nullptr);
  }
  return rv;
}

NS_IMETHODIMP nsMsgHdr::GetProperty(const char *propertyName, nsAString &resultProperty)
{
  NS_ENSURE_ARG_POINTER(propertyName);
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  nsCString val;
  if (NS_SUCCEEDED(m_entry->Props().GetString(propertyName, val))) {
    CopyUTF8toUTF16(val, resultProperty);
  } else {
    resultProperty.Truncate();
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetProperty(const char *propertyName, const nsAString &propertyStr)
{
  NS_ENSURE_ARG_POINTER(propertyName);
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  m_entry->Props().SetString(propertyName, NS_ConvertUTF16toUTF8(propertyStr));
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetStringProperty(const char *propertyName, const char *propertyValue)
{
  NS_ENSURE_ARG_POINTER(propertyName);
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  if (propertyValue) {
    m_entry->Props().SetString(propertyName, nsDependentCString(propertyValue));
  } else {
    m_entry->Props().Remove(propertyName);
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetStringProperty(const char *propertyName, char **aPropertyValue)
{
  NS_ENSURE_ARG_POINTER(propertyName);
  NS_ENSURE_ARG_POINTER(aPropertyValue);
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  return GetStringColumn(propertyName, aPropertyValue);
}

NS_IMETHODIMP nsMsgHdr::GetUint32Property(const char *propertyName, uint32_t *pResult)
{
  NS_ENSURE_ARG_POINTER(propertyName);
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  return m_entry->Props().GetUInt32(propertyName, pResult, 0);
}

NS_IMETHODIMP nsMsgHdr::SetUint32Property(const char *propertyName, uint32_t value)
{
  NS_ENSURE_ARG_POINTER(propertyName);
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  m_entry->Props().SetUInt32(propertyName, value);
  return NS_OK;
}


NS_IMETHODIMP nsMsgHdr::GetNumReferences(uint16_t *result)
{
  if (!(m_initedValues & REFERENCES_INITED)) {
    if (m_entry && !m_entry->mReferences.IsEmpty()) {
      ParseReferences(m_entry->mReferences.get());
    }
    m_initedValues |= REFERENCES_INITED;
  }

  if (result) {
    *result = m_references.Length();
  }
  return NS_OK;
}

nsresult nsMsgHdr::ParseReferences(const char *references)
{
  const char *startNextRef = references;
  nsAutoCString resultReference;
  nsCString messageId;
  GetMessageId(getter_Copies(messageId));

  while (startNextRef && *startNextRef)
  {
    startNextRef = GetNextReference(startNextRef, resultReference,
                                    startNextRef == references);
    // Don't add self-references.
    if (!resultReference.IsEmpty() && !resultReference.Equals(messageId))
      m_references.AppendElement(resultReference);
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetStringReference(int32_t refNum, nsACString& resultReference)
{
  nsresult err = NS_OK;

  if(!(m_initedValues & REFERENCES_INITED))
    GetNumReferences(nullptr); // it can handle the null

  if ((uint32_t)refNum < m_references.Length())
    resultReference = m_references.ElementAt(refNum);
  else
    err = NS_ERROR_ILLEGAL_VALUE;
  return err;
}

NS_IMETHODIMP nsMsgHdr::GetDate(PRTime *result)
{
  if (!(m_initedValues & CACHED_VALUES_INITED))
    InitCachedValues();

  *result = m_date;
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetDateInSeconds(uint32_t *aResult)
{
  NS_ENSURE_ARG_POINTER(aResult);
  *aResult = m_entry ? m_entry->mDateSec : 0;
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetMessageId(const char *messageId)
{
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  if (messageId && *messageId == '<') {
    nsAutoCString tempMessageID(messageId + 1);
    if (tempMessageID.CharAt(tempMessageID.Length() - 1) == '>') {
      tempMessageID.SetLength(tempMessageID.Length() - 1);
    }
    m_entry->mMessageId = tempMessageID;
  } else if (messageId) {
    m_entry->mMessageId.Assign(messageId);
  } else {
    m_entry->mMessageId.Truncate();
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetSubject(const char *subject)
{
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  if (subject) {
    m_entry->mSubject.Assign(subject);
  } else {
    m_entry->mSubject.Truncate();
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetAuthor(const char *author)
{
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  if (author) {
    m_entry->mSender.Assign(author);
  } else {
    m_entry->mSender.Truncate();
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetReferences(const char *references)
{
  NS_ENSURE_ARG_POINTER(references);
  m_references.Clear();
  ParseReferences(references);

  m_initedValues |= REFERENCES_INITED;

  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  m_entry->mReferences.Assign(references);
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetRecipients(const char *recipients)
{
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  if (recipients) {
    m_entry->mRecipients.Assign(recipients);
  } else {
    m_entry->mRecipients.Truncate();
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetCcList(const char *ccList)
{
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  if (ccList) {
    m_entry->mCcList.Assign(ccList);
  } else {
    m_entry->mCcList.Truncate();
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetBccList(const char *bccList)
{
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  if (bccList) {
    m_entry->mBccList.Assign(bccList);
  } else {
    m_entry->mBccList.Truncate();
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetMessageSize(uint32_t messageSize)
{
  m_messageSize = messageSize;
  if (m_entry) {
    m_entry->mSize = messageSize;
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetOfflineMessageSize(uint32_t *result)
{
  NS_ENSURE_ARG_POINTER(result);
  *result = m_entry ? m_entry->mOfflineSize : 0;
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetOfflineMessageSize(uint32_t messageSize)
{
  if (m_entry) {
    m_entry->mOfflineSize = messageSize;
  }
  return NS_OK;
}


NS_IMETHODIMP nsMsgHdr::SetLineCount(uint32_t lineCount)
{
  if (m_entry) {
    m_entry->mLineCount = lineCount;
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetStatusOffset(uint32_t statusOffset)
{
  if (m_entry) {
    m_entry->mStatusOffset = statusOffset;
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetDate(PRTime date)
{
  m_date = date;
  uint32_t seconds = 0;
  PRTime2Seconds(date, &seconds);
  if (m_entry) {
    m_entry->mDateSec = seconds;
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetStatusOffset(uint32_t *result)
{
  NS_ENSURE_ARG_POINTER(result);
  *result = m_entry ? m_entry->mStatusOffset : 0;
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetPriority(nsMsgPriorityValue priority)
{
  if (m_entry) {
    m_entry->mPriority = static_cast<uint32_t>(priority);
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetPriority(nsMsgPriorityValue *result)
{
  if (!result) {
    return NS_ERROR_NULL_POINTER;
  }
  *result = static_cast<nsMsgPriorityValue>(m_entry ? m_entry->mPriority : 0);
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetLabel(nsMsgLabelValue label)
{
  if (m_entry) {
    m_entry->mLabel = static_cast<uint32_t>(label);
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetLabel(nsMsgLabelValue *result)
{
  NS_ENSURE_ARG_POINTER(result);
  *result = m_entry ? m_entry->mLabel : 0;
  return NS_OK;
}

// I'd like to not store the account key, if the msg is in
// the same account as it was received in, to save disk space and memory.
// This might be problematic when a message gets moved...
// And I'm not sure if we should short circuit it here,
// or at a higher level where it might be more efficient.
NS_IMETHODIMP nsMsgHdr::SetAccountKey(const char *aAccountKey)
{
  return SetStringProperty("account", aAccountKey);
}

NS_IMETHODIMP nsMsgHdr::GetAccountKey(char **aResult)
{
  NS_ENSURE_ARG_POINTER(aResult);

  return GetStringProperty("account", aResult);
}


NS_IMETHODIMP nsMsgHdr::GetMessageOffset(uint64_t *result)
{
  NS_ENSURE_ARG(result);

  if (!m_entry || m_entry->mMsgOffset == UINT64_MAX) {
    *result = m_messageKey;
  } else {
    *result = m_entry->mMsgOffset;
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetMessageOffset(uint64_t offset)
{
  if (m_entry) {
    m_entry->mMsgOffset = offset;
  }
  return NS_OK;
}


NS_IMETHODIMP nsMsgHdr::GetMessageSize(uint32_t *result)
{
  NS_ENSURE_ARG_POINTER(result);
  *result = m_entry ? m_entry->mSize : 0;
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetLineCount(uint32_t *result)
{
  NS_ENSURE_ARG_POINTER(result);
  *result = m_entry ? m_entry->mLineCount : 0;
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::SetPriorityString(const char *priority)
{
  nsMsgPriorityValue priorityVal = nsMsgPriority::Default;

  // We can ignore |NS_MsgGetPriorityFromString()| return value,
  // since we set a default value for |priorityVal|.
  NS_MsgGetPriorityFromString(priority, priorityVal);

  return SetPriority(priorityVal);
}

NS_IMETHODIMP nsMsgHdr::GetAuthor(char* *resultAuthor)
{
  NS_ENSURE_ARG_POINTER(resultAuthor);
  *resultAuthor = ToNewCString(m_entry ? m_entry->mSender : EmptyCString());
  return *resultAuthor ? NS_OK : NS_ERROR_OUT_OF_MEMORY;
}

NS_IMETHODIMP nsMsgHdr::GetSubject(char* *resultSubject)
{
  NS_ENSURE_ARG_POINTER(resultSubject);
  *resultSubject = ToNewCString(m_entry ? m_entry->mSubject : EmptyCString());
  return *resultSubject ? NS_OK : NS_ERROR_OUT_OF_MEMORY;
}

NS_IMETHODIMP nsMsgHdr::GetRecipients(char* *resultRecipients)
{
  NS_ENSURE_ARG_POINTER(resultRecipients);
  *resultRecipients = ToNewCString(m_entry ? m_entry->mRecipients : EmptyCString());
  return *resultRecipients ? NS_OK : NS_ERROR_OUT_OF_MEMORY;
}

NS_IMETHODIMP nsMsgHdr::GetCcList(char * *resultCCList)
{
  NS_ENSURE_ARG_POINTER(resultCCList);
  *resultCCList = ToNewCString(m_entry ? m_entry->mCcList : EmptyCString());
  return *resultCCList ? NS_OK : NS_ERROR_OUT_OF_MEMORY;
}

NS_IMETHODIMP nsMsgHdr::GetBccList(char * *resultBCCList)
{
  NS_ENSURE_ARG_POINTER(resultBCCList);
  *resultBCCList = ToNewCString(m_entry ? m_entry->mBccList : EmptyCString());
  return *resultBCCList ? NS_OK : NS_ERROR_OUT_OF_MEMORY;
}

NS_IMETHODIMP nsMsgHdr::GetMessageId(char * *resultMessageId)
{
  NS_ENSURE_ARG_POINTER(resultMessageId);
  *resultMessageId = ToNewCString(m_entry ? m_entry->mMessageId : EmptyCString());
  return *resultMessageId ? NS_OK : NS_ERROR_OUT_OF_MEMORY;
}

NS_IMETHODIMP nsMsgHdr::GetMime2DecodedAuthor(nsAString &resultAuthor)
{
  return m_summary->GetMime2DecodedString(GetEntry(), "sender", resultAuthor);
}

NS_IMETHODIMP nsMsgHdr::GetMime2DecodedSubject(nsAString &resultSubject)
{
  return m_summary->GetMime2DecodedString(GetEntry(), "subject", resultSubject);
}

NS_IMETHODIMP nsMsgHdr::GetMime2DecodedRecipients(nsAString &resultRecipients)
{
  return m_summary->GetMime2DecodedString(GetEntry(), "recipients", resultRecipients);
}


NS_IMETHODIMP nsMsgHdr::GetAuthorCollationKey(uint32_t *len, uint8_t **resultAuthor)
{
  return m_summary->GetAddressCollationKey(GetEntry(), "sender", resultAuthor, len);
}

NS_IMETHODIMP nsMsgHdr::GetSubjectCollationKey(uint32_t *len, uint8_t **resultSubject)
{
  return m_summary->GetCollationKey(GetEntry(), "subject", resultSubject, len);
}

NS_IMETHODIMP nsMsgHdr::GetRecipientsCollationKey(uint32_t *len, uint8_t **resultRecipients)
{
  return m_summary->GetCollationKey(GetEntry(), "recipients", resultRecipients, len);
}

NS_IMETHODIMP nsMsgHdr::GetCharset(char **aCharset)
{
  NS_ENSURE_ARG_POINTER(aCharset);
  *aCharset = ToNewCString(m_entry ? m_entry->mCharset : EmptyCString());
  return *aCharset ? NS_OK : NS_ERROR_OUT_OF_MEMORY;
}

NS_IMETHODIMP nsMsgHdr::SetCharset(const char *aCharset)
{
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  if (aCharset) {
    m_entry->mCharset.Assign(aCharset);
  } else {
    m_entry->mCharset.Truncate();
  }
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetEffectiveCharset(nsACString &resultCharset)
{
  return m_summary->GetEffectiveCharset(m_entry, resultCharset);
}

NS_IMETHODIMP nsMsgHdr::SetThreadParent(nsMsgKey inKey)
{
  m_threadParent = inKey;
  if (inKey == m_messageKey) {
    NS_ASSERTION(false, "can't be your own parent");
  }
  if (m_entry) {
    m_entry->mThreadParent = m_threadParent;
  }
  m_initedValues |= THREAD_PARENT_INITED;
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetThreadParent(nsMsgKey *result)
{
  if (!(m_initedValues & THREAD_PARENT_INITED)) {
    m_threadParent = m_entry ? m_entry->mThreadParent : nsMsgKey_None;
    m_initedValues |= THREAD_PARENT_INITED;
  }
  *result = m_threadParent;
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetFolder(nsIMsgFolder **result)
{
  NS_ENSURE_ARG(result);

  if (m_summary && m_summary->m_folder)
  {
    *result = m_summary->m_folder;
    NS_ADDREF(*result);
  }
  else
    *result = nullptr;
  return NS_OK;
}

nsresult nsMsgHdr::SetStringColumn(const char *str, const char *colName)
{
  NS_ENSURE_ARG_POINTER(str);
  NS_ENSURE_ARG_POINTER(colName);
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  m_entry->Props().SetString(colName, nsDependentCString(str));
  return NS_OK;
}

nsresult nsMsgHdr::GetStringColumn(const char *colName, char **result)
{
  NS_ENSURE_ARG_POINTER(colName);
  NS_ENSURE_ARG_POINTER(result);
  *result = nullptr;
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  nsCString val;
  if (NS_FAILED(m_entry->Props().GetString(colName, val))) {
    val.Truncate();
  }
  *result = ToNewCString(val);
  return *result ? NS_OK : NS_ERROR_OUT_OF_MEMORY;
}

nsresult nsMsgHdr::SetUInt32Column(uint32_t value, const char *colName)
{
  NS_ENSURE_ARG_POINTER(colName);
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  m_entry->Props().SetUInt32(colName, value);
  return NS_OK;
}

nsresult nsMsgHdr::GetUInt32Column(const char *colName, uint32_t *pvalue, uint32_t defaultValue)
{
  NS_ENSURE_ARG_POINTER(colName);
  NS_ENSURE_ARG_POINTER(pvalue);
  if (!m_entry) {
    *pvalue = defaultValue;
    return NS_ERROR_NULL_POINTER;
  }
  return m_entry->Props().GetUInt32(colName, pvalue, defaultValue);
}

nsresult nsMsgHdr::SetUInt64Column(uint64_t value, const char *colName)
{
  NS_ENSURE_ARG_POINTER(colName);
  if (!m_entry) {
    return NS_ERROR_NULL_POINTER;
  }
  m_entry->Props().SetUInt64(colName, value);
  return NS_OK;
}

nsresult nsMsgHdr::GetUInt64Column(const char *colName, uint64_t *pvalue, uint64_t defaultValue)
{
  NS_ENSURE_ARG_POINTER(colName);
  NS_ENSURE_ARG_POINTER(pvalue);
  if (!m_entry) {
    *pvalue = defaultValue;
    return NS_ERROR_NULL_POINTER;
  }
  return m_entry->Props().GetUInt64(colName, pvalue, defaultValue);
}

/**
 * Roughly speaking, get the next message-id (starts with a '<' ends with a
 *  '>').  Except, we also try to handle the case where your reference is of
 *  a prehistoric vintage that just stuck any old random junk in there.  Our
 *  old logic would (unintentionally?) just trim the whitespace off the front
 *  and hand you everything after that.  We change things at all because that
 *  same behaviour does not make sense if we have already seen a proper message
 *  id.  We keep the old behaviour at all because it would seem to have
 *  benefits.  (See jwz's non-zero stats: http://www.jwz.org/doc/threading.html) 
 * So, to re-state, if there is a valid message-id in there at all, we only
 *  return valid message-id's (sans bracketing '<' and '>').  If there isn't,
 *  our result (via "references") is a left-trimmed copy of the string.  If
 *  there is nothing in there, our result is an empty string.)  We do require
 *  that you pass allowNonDelimitedReferences what it demands, though.
 * For example: "<valid@stuff> this stuff is invalid" would net you
 *  "valid@stuff" and "this stuff is invalid" as results.  We now only would
 *  provide "valid-stuff" and an empty string (which you should ignore) as
 *  results.  However "this stuff is invalid" would return itself, allowing
 *  anything relying on that behaviour to keep working.
 * 
 * Note: We accept anything inside the '<' and '>'; technically, we should want
 *  at least a '@' in there (per rfc 2822).  But since we're going out of our
 *  way to support weird things...
 * 
 * @param startNextRef The position to start at; this should either be the start
 *     of your references string or our return value from a previous call.
 * @param reference You pass a nsCString by reference, we put the reference we
 *     find in it, if we find one.  It may be empty!  Beware!
 * @param allowNonDelimitedReferences Should we support the
 *     pre-reasonable-standards form of In-Reply-To where it could be any
 *     arbitrary string and our behaviour was just to take off leading
 *     whitespace.  It only makes sense to pass true for your first call to this
 *     function, as if you are around to make a second call, it means we found
 *     a properly formatted message-id and so we should only look for more
 *     properly formatted message-ids.
 * @returns The next starting position of this routine, which may be pointing at
 *     a nul '\0' character to indicate termination.
 */ 
const char *nsMsgHdr::GetNextReference(const char *startNextRef,
                                       nsCString &reference,
                                       bool acceptNonDelimitedReferences)
{
  const char *ptr = startNextRef;
  const char *whitespaceEndedAt = nullptr;
  const char *firstMessageIdChar = nullptr;

  // make the reference result string empty by default; we will set it to
  //  something valid if the time comes.
  reference.Truncate();

  // walk until we find a '<', but keep track of the first point we found that
  //  was not whitespace (as defined by previous versions of this code.)
  for (bool foundLessThan = false; !foundLessThan; ptr++)
  {
    switch (*ptr)
    {
      case '\0':
        // if we are at the end of the string, we found some non-whitespace, and
        //  the caller requested that we accept non-delimited whitespace,
        //  give them that as their reference.  (otherwise, leave it empty)
        if (acceptNonDelimitedReferences && whitespaceEndedAt)
          reference = whitespaceEndedAt;
        return ptr;
      case ' ':
      case '\r':
      case '\n':
      case '\t':
        // do nothing, make default case mean you didn't get whitespace
        break;
      case '<':
        firstMessageIdChar = ++ptr; // skip over the '<'
        foundLessThan = true; // (flag to stop)
        // intentional fallthrough so whitespaceEndedAt will definitely have
        //  a non-NULL value, just in case the message-id is not valid (no '>')
        //  and the old-school support is desired.
        [[fallthrough]];
      default:
        if (!whitespaceEndedAt)
            whitespaceEndedAt = ptr;
        break;
    }
  }

  // keep going until we hit a '>' or hit the end of the string 
  for(; *ptr ; ptr++)
  {
    if (*ptr == '>')
    {
      // it's valid, update reference, making sure to stop before the '>'
      reference.Assign(firstMessageIdChar, ptr - firstMessageIdChar);
      // and return a start point just after the '>'
      return ++ptr;
    }
  }

  // we did not have a fully-formed, valid message-id, so consider falling back
  if (acceptNonDelimitedReferences && whitespaceEndedAt)
    reference = whitespaceEndedAt;
  return ptr;
}

bool nsMsgHdr::IsParentOf(nsIMsgDBHdr *possibleChild)
{
  uint16_t referenceToCheck = 0;
  possibleChild->GetNumReferences(&referenceToCheck);
  nsAutoCString reference;

  nsCString messageId;
  GetMessageId(getter_Copies(messageId));

  while (referenceToCheck > 0)
  {
    possibleChild->GetStringReference(referenceToCheck - 1, reference);

    if (reference.Equals(messageId))
      return true;
    // if reference didn't match, check if this ref is for a non-existent
    // header. If it is, continue looking at ancestors.
    nsCOMPtr <nsIMsgDBHdr> refHdr;
    if (!m_summary)
      break;
    (void) m_summary->GetMsgHdrForMessageID(reference.get(), getter_AddRefs(refHdr));
    if (refHdr)
      break;
    referenceToCheck--;
  }
  return false;
}

bool nsMsgHdr::IsAncestorOf(nsIMsgDBHdr *possibleChild)
{
  nsMsgHdr* curHdr = static_cast<nsMsgHdr*>(possibleChild);
  if (!curHdr || !curHdr->GetEntry() || curHdr->GetEntry()->mReferences.IsEmpty()) {
    return false;
  }

  nsCString messageId;
  GetMessageId(getter_Copies(messageId));
  return (curHdr->GetEntry()->mReferences.Find(messageId) != kNotFound);
}

NS_IMETHODIMP nsMsgHdr::GetIsRead(bool *isRead)
{
  NS_ENSURE_ARG_POINTER(isRead);
  uint32_t flags = m_entry ? m_entry->mFlags : m_flags;
  *isRead = !!(flags & nsMsgMessageFlags::Read);
  return NS_OK;
}

NS_IMETHODIMP nsMsgHdr::GetIsFlagged(bool *isFlagged)
{
  NS_ENSURE_ARG_POINTER(isFlagged);
  uint32_t flags = m_entry ? m_entry->mFlags : m_flags;
  *isFlagged = !!(flags & nsMsgMessageFlags::Marked);
  return NS_OK;
}

void nsMsgHdr::ReparentInThread(nsIMsgThread *thread)
{
  NS_WARNING("Borked message header, attempting to fix!");
  uint32_t numChildren;
  thread->GetNumChildren(&numChildren);
  // bail out early for the singleton thread case.
  if (numChildren == 1)
  {
    SetThreadParent(nsMsgKey_None);
    return;
  }
  else
  {
    nsCOMPtr<nsIMsgDBHdr> curHdr;
    // loop through thread, looking for our proper parent.
    for (uint32_t childIndex = 0; childIndex < numChildren; childIndex++)
    {
      thread->GetChildHdrAt(childIndex, getter_AddRefs(curHdr));
      // closed system, cast ok
      nsMsgHdr* curMsgHdr = static_cast<nsMsgHdr*>(curHdr.get());
      if (curHdr && curMsgHdr->IsParentOf(this))
      {
        nsMsgKey curHdrKey;
        curHdr->GetMessageKey(&curHdrKey);
        SetThreadParent(curHdrKey);
        return;
      }
    }
    // we didn't find it. So either the root header is our parent,
    // or we're the root.
    int32_t rootIndex;
    nsCOMPtr<nsIMsgDBHdr> rootHdr;
    thread->GetRootHdr(&rootIndex, getter_AddRefs(rootHdr));
    NS_ASSERTION(rootHdr, "thread has no root hdr - shouldn't happen");
    if (rootHdr)
    {
      nsMsgKey rootKey;
      rootHdr->GetMessageKey(&rootKey);
      // if we're the root, our thread parent is -1.
      SetThreadParent(rootKey == m_messageKey ? nsMsgKey_None : rootKey);
    }
  }
}

bool nsMsgHdr::IsAncestorKilled(uint32_t ancestorsToCheck)
{
  uint32_t flags = m_entry ? m_entry->mFlags : m_flags;
  bool isKilled = flags & nsMsgMessageFlags::Ignored;

  if (!isKilled)
  {
    nsMsgKey threadParent;
    GetThreadParent(&threadParent);

    if (threadParent == m_messageKey)
    {
      // isKilled is false by virtue of the enclosing if statement
      NS_ERROR("Thread is parent of itself, please fix!");
      nsCOMPtr<nsIMsgThread> thread;
      (void) m_summary->GetThreadContainingMsgHdr(this, getter_AddRefs(thread));
      if (!thread)
        return false;
      ReparentInThread(thread);
      // Something's wrong, but the problem happened some time ago, so erroring
      // out now is probably not a good idea. Ergo, we'll pretend to be OK, show
      // the user the thread (err on the side of caution), and let the assertion
      // alert debuggers to a problem.
      return false;
    }
    if (threadParent != nsMsgKey_None)
    {
      nsCOMPtr<nsIMsgDBHdr> parentHdr;
      (void) m_summary->GetMsgHdrForKey(threadParent, getter_AddRefs(parentHdr));

      if (parentHdr)
      {
        // More proofing against crashers. This crasher was derived from the
        // fact that something got borked, leaving is in hand with a circular
        // reference to borked headers inducing these loops. The defining
        // characteristic of these headers is that they don't actually seat
        // themselves in the thread properly.
        nsCOMPtr<nsIMsgThread> thread;
        (void) m_summary->GetThreadContainingMsgHdr(this, getter_AddRefs(thread));
        if (thread)
        {
          nsCOMPtr<nsIMsgDBHdr> claimant;
          (void) thread->GetChild(threadParent, getter_AddRefs(claimant));
          if (!claimant)
          {
            // attempt to reparent, and say the thread isn't killed,
            // erring on the side of safety.
            ReparentInThread(thread);
            return false;
          }
        }

        if (!ancestorsToCheck)
        {
          // We think we have a parent, but we have no more ancestors to check
          NS_ASSERTION(false, "cycle in parent relationship, please fix!");
          return false;
        }
        // closed system, cast ok
        nsMsgHdr* parent = static_cast<nsMsgHdr*>(parentHdr.get());
        return parent->IsAncestorKilled(ancestorsToCheck - 1);
      }
    }
  }
  return isKilled;
}

NS_IMETHODIMP nsMsgHdr::GetIsKilled(bool *isKilled)
{
  NS_ENSURE_ARG_POINTER(isKilled);
  *isKilled = false;
  nsCOMPtr<nsIMsgThread> thread;
  (void) m_summary->GetThreadContainingMsgHdr(this, getter_AddRefs(thread));
  // if we can't find the thread, let's at least check one level; maybe
  // the header hasn't been added to a thread yet.
  uint32_t numChildren = 1;
  if (thread)
    thread->GetNumChildren(&numChildren);
  if (!numChildren)
    return NS_ERROR_FAILURE;
  // We can't have as many ancestors as there are messages in the thread,
  // so tell IsAncestorKilled to only check numChildren - 1 ancestors.
  *isKilled = IsAncestorKilled(numChildren - 1);
  return NS_OK;
}

////////////////////////////////////////////////////////////////////////////////

#include "nsIStringEnumerator.h"
#include "nsAutoPtr.h"
class nsMsgPropertyEnumerator : public nsIUTF8StringEnumerator
{
public:
  NS_DECL_ISUPPORTS
  NS_DECL_NSIUTF8STRINGENUMERATOR

  explicit nsMsgPropertyEnumerator(nsMsgHdr* aHdr);

protected:
  virtual ~nsMsgPropertyEnumerator();
  nsTArray<nsCString> mNames;
  uint32_t mIndex;
};

nsMsgPropertyEnumerator::nsMsgPropertyEnumerator(nsMsgHdr* aHdr)
  : mIndex(0)
{
  if (aHdr && aHdr->GetEntry()) {
    aHdr->GetEntry()->Props().GetPropertyNames(mNames);
  }
}

nsMsgPropertyEnumerator::~nsMsgPropertyEnumerator()
{
}

NS_IMPL_ISUPPORTS(nsMsgPropertyEnumerator, nsIUTF8StringEnumerator)

NS_IMETHODIMP nsMsgPropertyEnumerator::GetNext(nsACString& aItem)
{
  if (mIndex >= mNames.Length()) {
    return NS_ERROR_FAILURE;
  }
  aItem = mNames[mIndex++];
  return NS_OK;
}

NS_IMETHODIMP nsMsgPropertyEnumerator::HasMore(bool *aResult)
{
  NS_ENSURE_ARG_POINTER(aResult);
  *aResult = (mIndex < mNames.Length());
  return NS_OK;
}

////////////////////////////////////////////////////////////////////////////////

NS_IMETHODIMP nsMsgHdr::GetPropertyEnumerator(nsIUTF8StringEnumerator** _result)
{
  nsMsgPropertyEnumerator* enumerator = new nsMsgPropertyEnumerator(this);
  if (!enumerator)
    return NS_ERROR_OUT_OF_MEMORY;

  NS_ADDREF(*_result = enumerator);
  return NS_OK;
}
