/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "msgCore.h"
#include "nsMailDatabase.h"
#include "nsDBFolderInfo.h"
#include "nsMsgLocalFolderHdrs.h"
#include "nsNetUtil.h"
#include "nsMsgOfflineImapOperation.h"
#include "nsMsgFolderFlags.h"
#include "mozilla/Logging.h"
#include "prprf.h"
#include "nsMsgUtils.h"
#include "nsIMsgPluggableStore.h"
#include "nsIMsgAccountManager.h"
#include "nsIMsgFolderCache.h"
#include "nsIMsgFolderCacheStore.h"
#include "nsMsgBaseCID.h"
#include "nsIStringEnumerator.h"
#include "nsMsgBaseCID.h"
#include "nsServiceManagerUtils.h"
#include "prprf.h"

extern PRLogModuleInfo *IMAPOffline;

using namespace mozilla;

nsMailDatabase::nsMailDatabase() : m_reparse(false)
{
}

nsMailDatabase::~nsMailDatabase()
{
}

// caller passes in upgrading==true if they want back a db even if the db is out of date.
// If so, they'll extract out the interesting info from the db, close it, delete it, and
// then try to open the db again, prior to reparsing.
nsresult nsMailDatabase::Open(nsMsgDBService* aDBService, nsIFile *aSummaryFile,
                              bool aCreate, bool aUpgrading)
{
#ifdef DEBUG
  nsString leafName;
  aSummaryFile->GetLeafName(leafName);
  if (!StringEndsWith(leafName, NS_LITERAL_STRING(".msf"),
                     nsCaseInsensitiveStringComparator()))
    NS_ERROR("non summary file passed into open\n");
#endif
  return nsMsgDatabase::Open(aDBService, aSummaryFile, aCreate, aUpgrading);
}

NS_IMETHODIMP nsMailDatabase::ForceClosed()
{
  m_offlineOps = nullptr;
  return nsMsgDatabase::ForceClosed();
}

nsresult nsMailDatabase::GetAllOfflineOpsTable()
{
  if (!m_offlineOps) {
    m_offlineOps = new SummaryList();
  }
  return NS_OK;
}

void nsMailDatabase::LoadOfflineOps()
{
  m_offlineOps = new SummaryList();
  if (m_dbName.IsEmpty()) {
    return;
  }
  nsresult rv = NS_OK;
  nsCOMPtr<nsIMsgFolderCacheStore> store =
    do_GetService(NS_MSGFOLDERCACHESTORE_CONTRACTID, &rv);
  if (NS_FAILED(rv) || !store) {
    return;
  }
  nsCOMPtr<nsIUTF8StringEnumerator> names;
  if (NS_FAILED(store->GetPropertyNames(m_dbName, getter_AddRefs(names))) ||
      !names) {
    return;
  }
  bool hasMore = false;
  while (NS_SUCCEEDED(names->HasMore(&hasMore)) && hasMore) {
    nsCString prop;
    if (NS_FAILED(names->GetNext(prop)) ||
        !StringBeginsWith(prop, NS_LITERAL_CSTRING("offlineOp:"))) {
      continue;
    }
    // Format: offlineOp:<opKey>:<field>
    int32_t secondColon = prop.FindChar(':', 10);
    if (secondColon <= 10) {
      continue;
    }
    nsAutoCString keyStr(Substring(prop, 10, secondColon - 10));
    uint32_t opKey = 0;
    if (PR_sscanf(keyStr.get(), "%u", &opKey) != 1) {
      continue;
    }
    nsAutoCString field(Substring(prop, secondColon + 1));
    nsCString val;
    if (NS_FAILED(store->GetProperty(m_dbName, prop, val))) {
      continue;
    }
    RefPtr<SummaryEntry> entry = m_offlineOps->GetEntry(opKey);
    if (!entry) {
      entry = new SummaryEntry(opKey);
      m_offlineOps->Add(entry);
    }
    entry->Props().SetString(field, val);
  }
}

void nsMailDatabase::SaveOfflineOps()
{
  if (m_dbName.IsEmpty()) {
    return;
  }
  nsresult rv = NS_OK;
  nsCOMPtr<nsIMsgFolderCacheStore> store =
    do_GetService(NS_MSGFOLDERCACHESTORE_CONTRACTID, &rv);
  if (NS_FAILED(rv) || !store) {
    return;
  }

  // Clear previously saved offlineOp:* entries for this folder.
  nsTArray<nsCString> toRemove;
  nsCOMPtr<nsIUTF8StringEnumerator> names;
  if (NS_SUCCEEDED(store->GetPropertyNames(m_dbName, getter_AddRefs(names))) &&
      names) {
    bool hasMore = false;
    while (NS_SUCCEEDED(names->HasMore(&hasMore)) && hasMore) {
      nsCString prop;
      if (NS_SUCCEEDED(names->GetNext(prop)) &&
          StringBeginsWith(prop, NS_LITERAL_CSTRING("offlineOp:"))) {
        toRemove.AppendElement(prop);
      }
    }
  }
  for (size_t i = 0; i < toRemove.Length(); i++) {
    store->RemoveProperty(m_dbName, toRemove[i]);
  }

  if (m_offlineOps) {
    uint32_t count = m_offlineOps->GetCount();
    for (uint32_t i = 0; i < count; i++) {
      SummaryEntry* entry = m_offlineOps->GetAt(i);
      if (!entry) {
        continue;
      }
      nsAutoCString prefix;
      prefix.AssignLiteral("offlineOp:");
      prefix.AppendInt(entry->GetKey());
      prefix.Append(':');
      for (auto iter = entry->Props().Table().ConstIter(); !iter.Done(); iter.Next()) {
        nsAutoCString fullKey(prefix);
        fullKey.Append(iter.Key());
        store->SetProperty(m_dbName, fullKey, iter.Data());
      }
    }
  }

  // Flush promptly so queued IMAP actions survive a crash.
  nsCOMPtr<nsIMsgAccountManager> accountMgr =
    do_GetService(NS_MSGACCOUNTMANAGER_CONTRACTID, &rv);
  if (NS_SUCCEEDED(rv) && accountMgr) {
    nsCOMPtr<nsIMsgFolderCache> folderCache;
    if (NS_SUCCEEDED(accountMgr->GetFolderCache(getter_AddRefs(folderCache))) &&
        folderCache) {
      folderCache->Commit(true);
    }
  }
}

NS_IMETHODIMP nsMailDatabase::StartBatch()
{
  return NS_OK;
}

NS_IMETHODIMP nsMailDatabase::EndBatch()
{
  SetSummaryValid(true);
  return NS_OK;
}

NS_IMETHODIMP nsMailDatabase::DeleteMessages(uint32_t aNumKeys, nsMsgKey* nsMsgKeys, nsIDBChangeListener *instigator)
{
  nsresult rv;
  if (m_folder)
  {
    bool isLocked;
    m_folder->GetLocked(&isLocked);
    if (isLocked)
    {
      NS_ASSERTION(false, "Some other operation is in progress");
      return NS_MSG_FOLDER_BUSY;
    }
  }

  rv = nsMsgDatabase::DeleteMessages(aNumKeys, nsMsgKeys, instigator);
  SetSummaryValid(true);
  return rv;
}

NS_IMETHODIMP nsMailDatabase::GetSummaryValid(bool *aResult)
{
  uint32_t version;
  m_dbFolderInfo->GetVersion(&version);
  if (GetCurVersion() != version)
  {
    *aResult = false;
    return NS_OK;
  }
  nsCOMPtr<nsIMsgPluggableStore> msgStore;
  if (!m_folder) {
    // If the folder is not set, we just return without checking the validity
    // of the summary file. For now, this is an expected condition when the
    // message database is being opened from a URL in 
    // nsMailboxUrl::GetMsgHdrForKey() which calls
    // nsMsgDBService::OpenMailDBFromFile() without a folder.
    // Returning an error here would lead to the deletion of the MSF in the
    // caller nsMsgDatabase::CheckForErrors().
    *aResult = true;
    return NS_OK;
  }
  nsresult rv = m_folder->GetMsgStore(getter_AddRefs(msgStore));
  NS_ENSURE_SUCCESS(rv, rv);
  return msgStore->IsSummaryFileValid(m_folder, this, aResult);
}

NS_IMETHODIMP nsMailDatabase::SetSummaryValid(bool aValid)
{
  nsMsgDatabase::SetSummaryValid(aValid);

  if (!m_folder)
    return NS_ERROR_NULL_POINTER;

  // If this is a virtual folder, there is no storage.
  bool flag;
  m_folder->GetFlag(nsMsgFolderFlags::Virtual, &flag);
  if (flag)
    return NS_OK;

  nsCOMPtr<nsIMsgPluggableStore> msgStore;
  nsresult rv = m_folder->GetMsgStore(getter_AddRefs(msgStore));
  NS_ENSURE_SUCCESS(rv, rv);
  return msgStore->SetSummaryFileValid(m_folder, this, aValid);
}

NS_IMETHODIMP nsMailDatabase::RemoveOfflineOp(nsIMsgOfflineImapOperation *op)
{
  nsresult rv = GetAllOfflineOpsTable();
  NS_ENSURE_SUCCESS(rv, rv);

  if (!op || !m_offlineOps) {
    return NS_ERROR_NULL_POINTER;
  }
  nsMsgOfflineImapOperation* offlineOp = static_cast<nsMsgOfflineImapOperation*>(op);
  SummaryEntry* row = offlineOp->GetEntry();
  if (!row) {
    return NS_ERROR_NULL_POINTER;
  }
  m_offlineOps->Remove(row);
  row->Clear();
  SaveOfflineOps();
  return NS_OK;
}

NS_IMETHODIMP nsMailDatabase::GetOfflineOpForKey(nsMsgKey msgKey, bool create, nsIMsgOfflineImapOperation **offlineOp)
{
  if (!IMAPOffline) {
    IMAPOffline = PR_NewLogModule("IMAPOFFLINE");
  }
  nsresult rv = GetAllOfflineOpsTable();
  NS_ENSURE_SUCCESS(rv, rv);

  if (!offlineOp || !m_offlineOps) {
    return NS_ERROR_NULL_POINTER;
  }

  *offlineOp = nullptr;

  RefPtr<SummaryEntry> offlineOpRow = m_offlineOps->GetEntry(msgKey);
  bool hadRow = (offlineOpRow != nullptr);

  if (!offlineOpRow && !create) {
    return NS_OK;
  }
  if (!offlineOpRow && create) {
    offlineOpRow = new SummaryEntry(msgKey);
    m_offlineOps->Add(offlineOpRow);
  }

  *offlineOp = new nsMsgOfflineImapOperation(this, offlineOpRow);
  if (*offlineOp) {
    (*offlineOp)->SetMessageKey(msgKey);
    NS_ADDREF(*offlineOp);
  }
  if (!hadRow && m_dbFolderInfo && *offlineOp) {
    nsCOMPtr<nsIMsgDBHdr> msgHdr;
    GetMsgHdrForKey(msgKey, getter_AddRefs(msgHdr));
    if (msgHdr) {
      uint32_t flags = 0;
      msgHdr->GetFlags(&flags);
      (*offlineOp)->SetNewFlags(flags);
    }
    int32_t newFlags = 0;
    m_dbFolderInfo->OrFlags(nsMsgFolderFlags::OfflineEvents, &newFlags);
  }

  return NS_OK;
}

NS_IMETHODIMP nsMailDatabase::EnumerateOfflineOps(nsISimpleEnumerator **enumerator)
{
  NS_ASSERTION(false, "not impl yet");
  return NS_ERROR_NOT_IMPLEMENTED;
}


NS_IMETHODIMP nsMailDatabase::ListAllOfflineOpIds(nsTArray<nsMsgKey> *offlineOpIds)
{
  NS_ENSURE_ARG(offlineOpIds);
  nsresult rv = GetAllOfflineOpsTable();
  NS_ENSURE_SUCCESS(rv, rv);
  if (!IMAPOffline) {
    IMAPOffline = PR_NewLogModule("IMAPOFFLINE");
  }

  if (m_offlineOps) {
    uint32_t count = m_offlineOps->GetCount();
    for (uint32_t i = 0; i < count; i++) {
      SummaryEntry* row = m_offlineOps->GetAt(i);
      if (!row) {
        continue;
      }
      nsMsgKey key = row->GetKey();
      offlineOpIds->AppendElement(key);
      if (MOZ_LOG_TEST(IMAPOffline, LogLevel::Info)) {
        nsCOMPtr<nsIMsgOfflineImapOperation> offlineOp;
        GetOfflineOpForKey(key, false, getter_AddRefs(offlineOp));
        if (offlineOp) {
          nsMsgOfflineImapOperation *logOp = static_cast<nsMsgOfflineImapOperation *>(offlineOp.get());
          if (logOp) {
            logOp->Log(IMAPOffline);
          }
        }
      }
    }
  }

  offlineOpIds->Sort();
  return NS_OK;
}

NS_IMETHODIMP nsMailDatabase::ListAllOfflineDeletes(nsTArray<nsMsgKey> *offlineDeletes)
{
  NS_ENSURE_ARG_POINTER(offlineDeletes);

  nsresult rv = GetAllOfflineOpsTable();
  NS_ENSURE_SUCCESS(rv, rv);
  if (m_offlineOps) {
    uint32_t count = m_offlineOps->GetCount();
    for (uint32_t i = 0; i < count; i++) {
      SummaryEntry* offlineOpRow = m_offlineOps->GetAt(i);
      if (!offlineOpRow) {
        continue;
      }
      RefPtr<nsMsgOfflineImapOperation> offlineOp =
        new nsMsgOfflineImapOperation(this, offlineOpRow);
      imapMessageFlagsType newFlags = 0;
      nsOfflineImapOperationType opType = 0;
      offlineOp->GetOperation(&opType);
      offlineOp->GetNewFlags(&newFlags);
      if ((opType & nsIMsgOfflineImapOperation::kMsgMoved) ||
          ((opType & nsIMsgOfflineImapOperation::kFlagsChanged) &&
           (newFlags & nsIMsgOfflineImapOperation::kMsgMarkedDeleted))) {
        offlineDeletes->AppendElement(offlineOpRow->GetKey());
      }
    }
  }
  return NS_OK;
}

// This is used to remember that the db is out of sync with the mail folder
// and needs to be regenerated.
void nsMailDatabase::SetReparse(bool reparse)
{
  m_reparse = reparse;
}

class nsMsgOfflineOpEnumerator : public nsISimpleEnumerator {
public:
  NS_DECL_ISUPPORTS
  NS_DECL_NSISIMPLEENUMERATOR

  explicit nsMsgOfflineOpEnumerator(nsMailDatabase* db);

protected:
  virtual ~nsMsgOfflineOpEnumerator();
  nsresult PrefetchNext();
  nsMailDatabase* mDB;
  uint32_t mIndex;
  nsCOMPtr<nsIMsgOfflineImapOperation> mResultOp;
  bool mDone;
  bool mNextPrefetched;
};

nsMsgOfflineOpEnumerator::nsMsgOfflineOpEnumerator(nsMailDatabase* db)
  : mDB(db), mIndex(0), mDone(false), mNextPrefetched(false)
{
  NS_ADDREF(mDB);
}

nsMsgOfflineOpEnumerator::~nsMsgOfflineOpEnumerator()
{
  NS_RELEASE(mDB);
}

NS_IMPL_ISUPPORTS(nsMsgOfflineOpEnumerator, nsISimpleEnumerator)

NS_IMETHODIMP nsMsgOfflineOpEnumerator::GetNext(nsISupports **aItem)
{
  NS_ENSURE_ARG_POINTER(aItem);

  nsresult rv = NS_OK;
  if (!mNextPrefetched) {
    rv = PrefetchNext();
  }
  if (NS_SUCCEEDED(rv) && mResultOp) {
    *aItem = mResultOp;
    NS_ADDREF(*aItem);
    mNextPrefetched = false;
  }
  return rv;
}

nsresult nsMsgOfflineOpEnumerator::PrefetchNext()
{
  if (!mDB || !mDB->m_offlineOps) {
    mDone = true;
    return NS_ERROR_FAILURE;
  }
  SummaryEntry* offlineOpRow = mDB->m_offlineOps->GetAt(mIndex++);
  if (!offlineOpRow) {
    mDone = true;
    return NS_ERROR_FAILURE;
  }
  mResultOp = new nsMsgOfflineImapOperation(mDB, offlineOpRow);
  mNextPrefetched = true;
  return NS_OK;
}

NS_IMETHODIMP nsMsgOfflineOpEnumerator::HasMoreElements(bool *aResult)
{
  NS_ENSURE_ARG_POINTER(aResult);

  if (!mNextPrefetched)
    PrefetchNext();
  *aResult = !mDone;
  return NS_OK;
}
