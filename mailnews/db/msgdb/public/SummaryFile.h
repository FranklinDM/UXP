/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#ifndef _SummaryFile_H_
#define _SummaryFile_H_

#include "SummaryTypes.h"
#include "nsCOMPtr.h"
#include "nsIFile.h"
#include "nsRefPtrHashtable.h"
#include "nsTArray.h"

// Reads and writes binary mail summary files.
class SummaryFile
{
public:
  // Read only the fixed header (and optionally the folder metadata bag)
  // without loading or allocating individual message entries.
  static nsresult ReadHeaderOnly(nsIFile* aSummaryFile,
                                 SummaryHeader& aHeader,
                                 SummaryPropertyBag* aFolderInfo = nullptr);

  // Read all sections from a summary file directly into in-memory structures.
  static nsresult ReadFile(
    nsIFile* aSummaryFile,
    SummaryHeader& aHeader,
    SummaryPropertyBag& aFolderInfo,
    SummaryList* aHeaders,
    SummaryList* aThreadsList,
    nsRefPtrHashtable<nsUint32HashKey, SummaryList>& aThreadEntries);

  // Atomically write all sections directly from in-memory structures.
  static nsresult WriteFile(
    nsIFile* aSummaryFile,
    const SummaryHeader& aHeader,
    const SummaryPropertyBag& aFolderInfo,
    const SummaryList* aHeaders,
    const nsRefPtrHashtable<nsUint32HashKey, SummaryList>& aThreadEntries);
};

#endif // _SummaryFile_H_