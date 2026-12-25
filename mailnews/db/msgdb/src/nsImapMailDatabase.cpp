/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <sys/stat.h>

#include "msgCore.h"
#include "nsImapMailDatabase.h"
#include "nsDBFolderInfo.h"

nsImapMailDatabase::nsImapMailDatabase()
{
}

nsImapMailDatabase::~nsImapMailDatabase()
{
}

NS_IMETHODIMP	nsImapMailDatabase::GetSummaryValid(bool *aResult)
{
  NS_ENSURE_ARG_POINTER(aResult);
  if (m_dbFolderInfo)
  {
    uint32_t version;
    m_dbFolderInfo->GetVersion(&version);
    *aResult = (GetCurVersion() == version);
  }
  else
      *aResult = false;

  return NS_OK;
}

NS_IMETHODIMP	nsImapMailDatabase::SetSummaryValid(bool valid)
{
  if (m_dbFolderInfo)
  {
    m_dbFolderInfo->SetVersion(valid ? GetCurVersion() : 0);
    Commit(nsMsgDBCommitType::kLargeCommit);
  }
  return NS_OK;
}

// IMAP does not set local file flags, override does nothing
void nsImapMailDatabase::UpdateFolderFlag(nsIMsgDBHdr * /* msgHdr */, bool /* bSet */,
                                          nsMsgMessageFlagType /* flag */, nsIOutputStream ** /* ppFileStream */)
{
}

// We override this to avoid our parent class (nsMailDatabase)'s 
// grabbing of the folder semaphore, and bailing on failure.
NS_IMETHODIMP nsImapMailDatabase::DeleteMessages(uint32_t aNumKeys, nsMsgKey* nsMsgKeys, nsIDBChangeListener *instigator)
{
  return nsMsgDatabase::DeleteMessages(aNumKeys, nsMsgKeys, instigator);
}

// override so nsMailDatabase methods that deal with m_folderStream are *not* called
NS_IMETHODIMP nsImapMailDatabase::StartBatch()
{
  return NS_OK;
}

NS_IMETHODIMP nsImapMailDatabase::EndBatch()
{
  return NS_OK;
}

nsresult nsImapMailDatabase::AdjustExpungedBytesOnDelete(nsIMsgDBHdr *msgHdr)
{
  uint32_t msgFlags;
  msgHdr->GetFlags(&msgFlags);
  if (msgFlags & nsMsgMessageFlags::Offline && m_dbFolderInfo)
  {
    uint32_t size = 0;
    (void)msgHdr->GetOfflineMessageSize(&size);
    return m_dbFolderInfo->ChangeExpungedBytes (size);
  }
  return NS_OK;
}

NS_IMETHODIMP nsImapMailDatabase::ForceClosed()
{
  m_pendingHdrs.Clear();
  return nsMailDatabase::ForceClosed();
}

nsresult nsImapMailDatabase::GetAllPendingHdrsTable()
{
  return NS_OK;
}

NS_IMETHODIMP nsImapMailDatabase::AddNewHdrToDB(nsIMsgDBHdr *newHdr, bool notify)
{
  nsresult rv = nsMsgDatabase::AddNewHdrToDB(newHdr, notify);
  if (NS_SUCCEEDED(rv)) {
    rv = UpdatePendingAttributes(newHdr);
  }
  return rv;
}

NS_IMETHODIMP nsImapMailDatabase::UpdatePendingAttributes(nsIMsgDBHdr* aNewHdr)
{
  if (m_pendingHdrs.Count() == 0) {
    return NS_OK;
  }
  nsCString messageId;
  aNewHdr->GetMessageId(getter_Copies(messageId));
  SummaryPropertyBag* pending = nullptr;
  if (!m_pendingHdrs.Get(messageId, &pending) || !pending) {
    return NS_OK;
  }

  uint32_t existingFlags = 0;
  aNewHdr->GetFlags(&existingFlags);
  nsMsgHdr* msgHdr = static_cast<nsMsgHdr*>(aNewHdr);
  SummaryEntry* row = msgHdr->GetEntry();
  if (row) {
    for (auto iter = pending->Table().ConstIter(); !iter.Done(); iter.Next()) {
      row->Props().SetString(iter.Key(), iter.Data());
    }
  }
  msgHdr->ClearCachedValues();
  uint32_t resultFlags = 0;
  msgHdr->OrFlags(existingFlags, &resultFlags);
  m_pendingHdrs.Remove(messageId);
  return NS_OK;
}

nsresult nsImapMailDatabase::GetRowForPendingHdr(nsIMsgDBHdr *pendingHdr,
                                                 SummaryEntry **row)
{
  // Unused after direct m_pendingHdrs lookup; kept for header compat.
  return NS_ERROR_NOT_IMPLEMENTED;
}

static SummaryPropertyBag*
GetOrCreatePendingBag(nsClassHashtable<nsCStringHashKey, SummaryPropertyBag>& aTable,
                      nsIMsgDBHdr* aPendingHdr)
{
  nsCString messageId;
  aPendingHdr->GetMessageId(getter_Copies(messageId));
  if (messageId.IsEmpty()) {
    return nullptr;
  }
  SummaryPropertyBag* bag = nullptr;
  if (!aTable.Get(messageId, &bag) || !bag) {
    bag = new SummaryPropertyBag();
    aTable.Put(messageId, bag);
  }
  return bag;
}

NS_IMETHODIMP nsImapMailDatabase::SetAttributeOnPendingHdr(nsIMsgDBHdr *pendingHdr,
                                                         const char *property,
                                                         const char *propertyVal)
{
  NS_ENSURE_ARG_POINTER(pendingHdr);
  NS_ENSURE_ARG_POINTER(property);
  SummaryPropertyBag* bag = GetOrCreatePendingBag(m_pendingHdrs, pendingHdr);
  if (!bag) {
    return NS_ERROR_FAILURE;
  }
  if (propertyVal) {
    bag->SetString(property, nsDependentCString(propertyVal));
  } else {
    bag->Remove(property);
  }
  return NS_OK;
}

NS_IMETHODIMP
nsImapMailDatabase::SetUint32AttributeOnPendingHdr(nsIMsgDBHdr *pendingHdr,
                                                   const char *property,
                                                   uint32_t propertyVal)
{
  NS_ENSURE_ARG_POINTER(pendingHdr);
  NS_ENSURE_ARG_POINTER(property);
  SummaryPropertyBag* bag = GetOrCreatePendingBag(m_pendingHdrs, pendingHdr);
  if (!bag) {
    return NS_ERROR_FAILURE;
  }
  bag->SetUInt32(property, propertyVal);
  return NS_OK;
}

NS_IMETHODIMP
nsImapMailDatabase::SetUint64AttributeOnPendingHdr(nsIMsgDBHdr *aPendingHdr,
                                                   const char *aProperty,
                                                   uint64_t aPropertyVal)
{
  NS_ENSURE_ARG_POINTER(aPendingHdr);
  NS_ENSURE_ARG_POINTER(aProperty);
  SummaryPropertyBag* bag = GetOrCreatePendingBag(m_pendingHdrs, aPendingHdr);
  if (!bag) {
    return NS_ERROR_FAILURE;
  }
  bag->SetUInt64(aProperty, aPropertyVal);
  return NS_OK;
}
