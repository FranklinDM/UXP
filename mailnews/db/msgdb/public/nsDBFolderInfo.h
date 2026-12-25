/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/* This class encapsulates the global information about a folder stored in the
 * summary file.
 */
#ifndef _nsDBFolderInfo_H
#define _nsDBFolderInfo_H

#include "mozilla/MemoryReporting.h"
#include "nsStringGlue.h"
#include "MailNewsTypes.h"
#include "SummaryTypes.h"
#include "nsTArray.h"
#include "nsIDBFolderInfo.h"
#include <time.h>

class nsMsgDatabase;

class nsDBFolderInfo : public nsIDBFolderInfo
{
public:
  friend class nsMsgDatabase;

  explicit nsDBFolderInfo(nsMsgDatabase* mdb);

  NS_DECL_ISUPPORTS
  NS_DECL_NSIDBFOLDERINFO

  nsresult  InitNew();
  bool      TestFlag(int32_t flags);
  int16_t   GetIMAPHierarchySeparator() { return m_IMAPHierarchySeparator; }
  void      SetIMAPHierarchySeparator(int16_t hierarchyDelimiter) { m_IMAPHierarchySeparator = hierarchyDelimiter; }
  void      ChangeImapTotalPendingMessages(int32_t delta);
  void      ChangeImapUnreadPendingMessages(int32_t delta);

  nsresult  InitFromExistingDB();
  SummaryEntry* GetEntry() { return m_entry; }

  nsTArray<nsMsgKey> m_lateredKeys; // list of latered messages

  virtual size_t SizeOfExcludingThis(mozilla::MallocSizeOf aMallocSizeOfFun) const
  {
    return m_lateredKeys.ShallowSizeOfExcludingThis(aMallocSizeOfFun) +
           (m_entry ? m_entry->SizeOfExcludingThis(aMallocSizeOfFun) : 0);
  }
  virtual size_t SizeOfIncludingThis(mozilla::MallocSizeOf aMallocSizeOfFun) const
  {
    return aMallocSizeOfFun(this) + SizeOfExcludingThis(aMallocSizeOfFun);
  }

protected:
  virtual ~nsDBFolderInfo();

  nsresult LoadMemberVariables();
  nsresult AdjustHighWater(nsMsgKey highWater, bool force);
  void     ReleaseExternalReferences(); // let go of any references to other objects.

  int64_t   m_folderSize;
  int64_t   m_expungedBytes; // sum of size of deleted messages in folder
  uint32_t  m_folderDate;
  nsMsgKey  m_highWaterMessageKey; // largest news article number or imap uid whose header we've seen

  //  m_numUnreadMessages and m_numMessages can never be negative. 0 means 'no msgs'.
  int32_t   m_numUnreadMessages;
  int32_t   m_numMessages;    // includes expunged and ignored messages

  int32_t   m_flags;  // folder specific flags. This holds things like re-use thread pane,
  // configured for off-line use, use default retrieval, purge article/header options

  uint16_t  m_version;                // for upgrading...
  int16_t   m_IMAPHierarchySeparator; // imap path separator

  // IMAP only
  int32_t   m_ImapUidValidity;
  int32_t   m_totalPendingMessages;
  int32_t   m_unreadPendingMessages;

  // news only (for now)
  nsMsgKey  m_expiredMark; // Highest invalid article number in group - for expiring

  nsMsgDatabase*     m_summary;
  RefPtr<SummaryEntry> m_entry;

  nsCString m_charSet;
  bool      m_charSetOverride;
};

#endif
