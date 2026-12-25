/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "SummaryTypes.h"
#include "prprf.h"

bool SummaryPropertyBag::Has(const char* aName) const
{
  if (!aName) {
    return false;
  }
  return mProps.Contains(nsDependentCString(aName));
}

void SummaryPropertyBag::Remove(const char* aName)
{
  if (!aName) {
    return;
  }
  mProps.Remove(nsDependentCString(aName));
}

void SummaryPropertyBag::SetString(const char* aName, const nsACString& aValue)
{
  if (!aName) {
    return;
  }
  SetString(nsDependentCString(aName), aValue);
}

void SummaryPropertyBag::SetString(const nsACString& aName, const nsACString& aValue)
{
  mProps.Put(aName, nsCString(aValue));
}

namespace {

template <typename T>
static nsresult GetParsedInt(const SummaryPropertyBag::PropTable& aProps,
                             const char* aName,
                             const char* aFmt,
                             T* aResult,
                             T aDefault)
{
  if (!aResult) {
    return NS_ERROR_NULL_POINTER;
  }
  if (!aName) {
    *aResult = aDefault;
    return NS_ERROR_NULL_POINTER;
  }
  nsCString val;
  if (!aProps.Get(nsDependentCString(aName), &val)) {
    *aResult = aDefault;
    return NS_OK;
  }
  T parsed = aDefault;
  *aResult = (PR_sscanf(val.get(), aFmt, &parsed) == 1) ? parsed : aDefault;
  return NS_OK;
}

template <typename T>
static void SetFormattedInt(SummaryPropertyBag::PropTable& aProps,
                            const nsACString& aName,
                            T aValue)
{
  nsAutoCString s;
  s.AppendInt(aValue);
  aProps.Put(aName, s);
}

} // anonymous namespace

void SummaryPropertyBag::SetUInt32(const char* aName, uint32_t aValue)
{
  if (!aName) {
    return;
  }
  SetFormattedInt(mProps, nsDependentCString(aName), aValue);
}

void SummaryPropertyBag::SetUInt32(const nsACString& aName, uint32_t aValue)
{
  SetFormattedInt(mProps, aName, aValue);
}

void SummaryPropertyBag::SetInt32(const char* aName, int32_t aValue)
{
  if (!aName) {
    return;
  }
  SetFormattedInt(mProps, nsDependentCString(aName), aValue);
}

void SummaryPropertyBag::SetInt32(const nsACString& aName, int32_t aValue)
{
  SetFormattedInt(mProps, aName, aValue);
}

void SummaryPropertyBag::SetUInt64(const char* aName, uint64_t aValue)
{
  if (!aName) {
    return;
  }
  SetFormattedInt(mProps, nsDependentCString(aName), aValue);
}

void SummaryPropertyBag::SetUInt64(const nsACString& aName, uint64_t aValue)
{
  SetFormattedInt(mProps, aName, aValue);
}

void SummaryPropertyBag::SetInt64(const char* aName, int64_t aValue)
{
  if (!aName) {
    return;
  }
  SetFormattedInt(mProps, nsDependentCString(aName), aValue);
}

void SummaryPropertyBag::SetInt64(const nsACString& aName, int64_t aValue)
{
  SetFormattedInt(mProps, aName, aValue);
}

void SummaryPropertyBag::CopyFrom(const SummaryPropertyBag& aOther)
{
  mProps.Clear();
  for (auto iter = aOther.mProps.ConstIter(); !iter.Done(); iter.Next()) {
    mProps.Put(iter.Key(), iter.Data());
  }
}

nsresult SummaryPropertyBag::GetString(const char* aName, nsACString& aResult) const
{
  if (!aName) {
    return NS_ERROR_NULL_POINTER;
  }
  return GetString(nsDependentCString(aName), aResult);
}

nsresult SummaryPropertyBag::GetString(const nsACString& aName, nsACString& aResult) const
{
  nsCString val;
  if (!mProps.Get(aName, &val)) {
    return NS_ERROR_FAILURE;
  }
  aResult = val;
  return NS_OK;
}

nsresult SummaryPropertyBag::GetUInt32(const char* aName, uint32_t* aResult, uint32_t aDefault) const
{
  return GetParsedInt(mProps, aName, "%u", aResult, aDefault);
}

nsresult SummaryPropertyBag::GetInt32(const char* aName, int32_t* aResult, int32_t aDefault) const
{
  return GetParsedInt(mProps, aName, "%d", aResult, aDefault);
}

nsresult SummaryPropertyBag::GetUInt64(const char* aName, uint64_t* aResult, uint64_t aDefault) const
{
  return GetParsedInt(mProps, aName, "%llu", aResult, aDefault);
}

nsresult SummaryPropertyBag::GetInt64(const char* aName, int64_t* aResult, int64_t aDefault) const
{
  return GetParsedInt(mProps, aName, "%lld", aResult, aDefault);
}

void SummaryPropertyBag::GetPropertyNames(nsTArray<nsCString>& aNames) const
{
  aNames.Clear();
  for (auto iter = mProps.ConstIter(); !iter.Done(); iter.Next()) {
    aNames.AppendElement(iter.Key());
  }
}

size_t SummaryPropertyBag::SizeOfExcludingThis(mozilla::MallocSizeOf aMallocSizeOf) const
{
  size_t n = mProps.ShallowSizeOfExcludingThis(aMallocSizeOf);
  for (auto iter = mProps.ConstIter(); !iter.Done(); iter.Next()) {
    n += iter.Key().SizeOfExcludingThisIfUnshared(aMallocSizeOf);
    n += iter.Data().SizeOfExcludingThisIfUnshared(aMallocSizeOf);
  }
  return n;
}

// SummaryStringTable

uint32_t SummaryStringTable::Intern(const nsACString& aStr)
{
  uint32_t idx = 0;
  if (mIndex.Get(aStr, &idx)) {
    return idx;
  }
  idx = static_cast<uint32_t>(mStrings.Length());
  mStrings.AppendElement(aStr);
  mIndex.Put(aStr, idx);
  return idx;
}

const nsCString& SummaryStringTable::Get(uint32_t aIndex) const
{
  if (aIndex >= mStrings.Length()) {
    return EmptyCString();
  }
  return mStrings[aIndex];
}

// SummaryList

void SummaryList::Add(SummaryEntry* aRow)
{
  if (!aRow) {
    return;
  }
  uint32_t key = aRow->GetKey();
  uint32_t existingIdx = 0;
  if (mKeyToIndex.Get(key, &existingIdx)) {
    mRows[existingIdx] = aRow;
    return;
  }
  uint32_t newIdx = static_cast<uint32_t>(mRows.Length());
  mRows.AppendElement(aRow);
  mKeyToIndex.Put(key, newIdx);
}

bool SummaryList::Remove(uint32_t aKey)
{
  uint32_t idx = 0;
  if (!mKeyToIndex.Get(aKey, &idx)) {
    return false;
  }
  mKeyToIndex.Remove(aKey);
  mRows.RemoveElementAt(idx);
  for (uint32_t i = idx; i < mRows.Length(); i++) {
    mKeyToIndex.Put(mRows[i]->GetKey(), i);
  }
  return true;
}

bool SummaryList::Remove(SummaryEntry* aRow)
{
  if (!aRow) {
    return false;
  }
  return Remove(aRow->GetKey());
}

bool SummaryList::HasKey(uint32_t aKey) const
{
  return mKeyToIndex.Contains(aKey);
}

SummaryEntry* SummaryList::GetEntry(uint32_t aKey) const
{
  uint32_t idx = 0;
  if (!mKeyToIndex.Get(aKey, &idx) || idx >= mRows.Length()) {
    return nullptr;
  }
  return mRows[idx];
}

SummaryEntry* SummaryList::GetAt(uint32_t aIndex) const
{
  if (aIndex >= mRows.Length()) {
    return nullptr;
  }
  return mRows[aIndex];
}

int32_t SummaryList::IndexOfKey(uint32_t aKey) const
{
  uint32_t idx = 0;
  if (!mKeyToIndex.Get(aKey, &idx)) {
    return -1;
  }
  return static_cast<int32_t>(idx);
}

void SummaryList::Move(SummaryEntry* aRow, uint32_t aToIndex)
{
  if (!aRow) {
    return;
  }
  int32_t fromIdx = IndexOfKey(aRow->GetKey());
  if (fromIdx < 0) {
    return;
  }
  if (aToIndex >= mRows.Length()) {
    aToIndex = mRows.Length() > 0 ? static_cast<uint32_t>(mRows.Length() - 1) : 0;
  }
  if (static_cast<uint32_t>(fromIdx) == aToIndex) {
    return;
  }
  RefPtr<SummaryEntry> row = mRows[fromIdx];
  mRows.RemoveElementAt(fromIdx);
  mRows.InsertElementAt(aToIndex, row);
  uint32_t start = static_cast<uint32_t>(fromIdx) < aToIndex
                     ? static_cast<uint32_t>(fromIdx) : aToIndex;
  uint32_t end = static_cast<uint32_t>(fromIdx) > aToIndex
                   ? static_cast<uint32_t>(fromIdx) : aToIndex;
  for (uint32_t i = start; i <= end && i < mRows.Length(); i++) {
    mKeyToIndex.Put(mRows[i]->GetKey(), i);
  }
}

void SummaryList::Clear()
{
  mRows.Clear();
  mKeyToIndex.Clear();
  mMetaRow = nullptr;
}
