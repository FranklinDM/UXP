/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "msgCore.h"
#include "nsMsgDatabase.h"
#include "nsMsgMessageFlags.h"
#include "nsDataHashtable.h"
#include "nsHashKeys.h"
#include "nsTArray.h"
#include "nsCRT.h"

namespace {

struct Container
{
  SummaryEntry* entry;
  Container* parent;
  Container* child;
  Container* next;

  Container()
    : entry(nullptr), parent(nullptr), child(nullptr), next(nullptr)
  {
  }

  bool IsDummy() const { return entry == nullptr; }

  bool FindChild(const Container* aTarget) const
  {
    for (const Container* c = child; c; c = c->next) {
      if (c == aTarget || c->FindChild(aTarget)) {
        return true;
      }
    }
    return false;
  }

  void UnlinkFromParent()
  {
    if (!parent) {
      return;
    }
    Container* prev = nullptr;
    for (Container* c = parent->child; c; c = c->next) {
      if (c == this) {
        if (prev) {
          prev->next = c->next;
        } else {
          parent->child = c->next;
        }
        c->next = nullptr;
        c->parent = nullptr;
        return;
      }
      prev = c;
    }
  }

  void AddChild(Container* aChild)
  {
    if (!aChild) {
      return;
    }
    aChild->UnlinkFromParent();
    aChild->parent = this;
    aChild->next = child;
    child = aChild;
  }

  void ReverseChildren()
  {
    if (!child) {
      return;
    }
    Container* prev = nullptr;
    Container* curr = child;
    while (curr) {
      Container* next = curr->next;
      curr->next = prev;
      prev = curr;
      curr = next;
    }
    child = prev;
    for (Container* c = child; c; c = c->next) {
      c->ReverseChildren();
    }
  }
};

// Normalize a Message-ID per RFC 5256 section 3.1.A: strip surrounding
// angle brackets and double-quotes while preserving case sensitivity.
// msgdb stores mMessageId without '<>' while mReferences contains '<>'-wrapped
// IDs, so normalizing both ensures idTable lookups always match.
static void
NormalizeMessageId(const nsACString& aRaw, nsACString& aOut)
{
  aOut.Truncate();
  const char* p = aRaw.BeginReading();
  const char* end = aRaw.EndReading();
  while (p < end && (*p == '<' || *p == ' ' || *p == '\t')) {
    p++;
  }
  while (end > p && (end[-1] == '>' || end[-1] == ' ' || end[-1] == '\t')) {
    end--;
  }
  while (p < end) {
    if (*p != '"') {
      aOut.Append(*p);
    }
    p++;
  }
}

// Parse message IDs from a References header.
static void
ParseReferences(const nsACString& aRefs, nsTArray<nsCString>& aOut)
{
  aOut.Clear();
  const char* p = aRefs.BeginReading();
  const char* end = aRefs.EndReading();
  bool foundBracket = false;
  while (p < end) {
    while (p < end && *p != '<') {
      p++;
    }
    if (p >= end) {
      break;
    }
    const char* start = p;
    while (p < end && *p != '>') {
      p++;
    }
    if (p < end && *p == '>') {
      p++;
      if (p > start + 2) {
        nsAutoCString norm;
        NormalizeMessageId(Substring(start, p), norm);
        if (!norm.IsEmpty()) {
          aOut.AppendElement(norm);
          foundBracket = true;
        }
      }
    }
  }
  if (!foundBracket) {
    // msgdb stores References as space-separated IDs without '<>'.
    p = aRefs.BeginReading();
    while (p < end) {
      while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) {
        p++;
      }
      const char* start = p;
      while (p < end && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        p++;
      }
      if (p > start) {
        nsAutoCString norm;
        NormalizeMessageId(Substring(start, p), norm);
        if (!norm.IsEmpty()) {
          aOut.AppendElement(norm);
        }
      }
    }
  }
}

static bool
IsSpaceOrTab(char c)
{
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Match subj-blob: "[" *BLOBCHAR "]" *WSP. Returns pointer past blob, or nullptr.
static const char*
SkipSubjBlob(const char* p, const char* end)
{
  if (p >= end || *p != '[') {
    return nullptr;
  }
  const char* q = p + 1;
  while (q < end && *q != '[' && *q != ']') {
    q++;
  }
  if (q >= end || *q != ']') {
    return nullptr;
  }
  q++;
  while (q < end && *q == ' ') {
    q++;
  }
  return q;
}

// Match subj-refwd: ("re" / ("fw" ["d"])) *WSP [subj-blob] ":".
static const char*
SkipSubjReFwd(const char* p, const char* end)
{
  const char* q = nullptr;
  if (end - p >= 2 &&
      (p[0] == 'R' || p[0] == 'r') &&
      (p[1] == 'E' || p[1] == 'e')) {
    q = p + 2;
  } else if (end - p >= 2 &&
             (p[0] == 'F' || p[0] == 'f') &&
             (p[1] == 'W' || p[1] == 'w')) {
    q = p + 2;
    if (q < end && (*q == 'D' || *q == 'd')) {
      q++;
    }
  } else {
    return nullptr;
  }

  while (q < end && *q == ' ') {
    q++;
  }
  if (q < end && *q == '[') {
    const char* afterBlob = SkipSubjBlob(q, end);
    if (!afterBlob) {
      return nullptr;
    }
    q = afterBlob;
  }
  if (q < end && *q == ':') {
    return q + 1;
  }
  return nullptr;
}

// Extract the base subject per RFC 5256 section 2.1.
// Returns true if any reply/forward marker was stripped.
static bool
ExtractBaseSubject(const nsACString& aSubject, nsACString& aOut)
{
  // Step (1): Convert tabs/continuations and collapse multiple spaces.
  nsAutoCString work;
  bool inSpace = false;
  for (const char* p = aSubject.BeginReading(); p < aSubject.EndReading(); p++) {
    if (IsSpaceOrTab(*p)) {
      if (!inSpace) {
        work.Append(' ');
        inSpace = true;
      }
    } else {
      work.Append(*p);
      inSpace = false;
    }
  }

  bool isReplyOrFwd = false;
  uint32_t start = 0;
  uint32_t end = work.Length();

  while (true) {
    // Step (2): Strip trailing "(fwd)" and whitespace.
    bool trimmed = true;
    while (trimmed) {
      trimmed = false;
      while (end > start && work[end - 1] == ' ') {
        end--;
        trimmed = true;
      }
      if (end - start >= 5) {
        const char* tail = work.BeginReading() + end - 5;
        if (tail[0] == '(' &&
            (tail[1] == 'F' || tail[1] == 'f') &&
            (tail[2] == 'W' || tail[2] == 'w') &&
            (tail[3] == 'D' || tail[3] == 'd') &&
            tail[4] == ')') {
          end -= 5;
          isReplyOrFwd = true;
          trimmed = true;
        }
      }
    }

    // Steps (3)-(5): Strip subj-leader and non-emptying subj-blob prefixes.
    bool strippedPrefix = true;
    while (strippedPrefix) {
      strippedPrefix = false;
      const char* base = work.BeginReading();
      const char* p = base + start;
      const char* pEnd = base + end;

      while (p < pEnd && *p == ' ') {
        p++;
        strippedPrefix = true;
      }

      // Skip zero or more subj-blobs followed by subj-refwd.
      const char* scan = p;
      while (scan < pEnd && *scan == '[') {
        const char* afterBlob = SkipSubjBlob(scan, pEnd);
        if (!afterBlob) {
          break;
        }
        scan = afterBlob;
      }
      const char* afterReFwd = SkipSubjReFwd(scan, pEnd);
      if (afterReFwd) {
        p = afterReFwd;
        isReplyOrFwd = true;
        strippedPrefix = true;
      } else if (p < pEnd && *p == '[') {
        // Step (4): Strip single subj-blob if non-empty text remains.
        const char* afterBlob = SkipSubjBlob(p, pEnd);
        if (afterBlob && afterBlob < pEnd) {
          p = afterBlob;
          strippedPrefix = true;
        }
      }

      start = static_cast<uint32_t>(p - base);
    }

    // Step (6): Strip "[fwd:" ... "]" wrapper and repeat from step (2).
    if (end - start >= 6) {
      const char* p = work.BeginReading() + start;
      if (p[0] == '[' &&
          (p[1] == 'F' || p[1] == 'f') &&
          (p[2] == 'W' || p[2] == 'w') &&
          (p[3] == 'D' || p[3] == 'd') &&
          p[4] == ':' &&
          work[end - 1] == ']') {
        start += 5;
        end--;
        isReplyOrFwd = true;
        continue;
      }
    }
    break;
  }

  aOut.Assign(Substring(work, start, end - start));
  return isReplyOrFwd;
}

static bool
FindSubtreeSubject(Container* aContainer, nsACString& aOut, bool& aWasRe)
{
  SummaryEntry* e = aContainer->entry;
  if (!e && aContainer->child) {
    for (Container* c = aContainer->child; c; c = c->next) {
      if (c->entry) {
        e = c->entry;
        break;
      }
    }
  }
  if (!e || e->mSubject.IsEmpty()) {
    return false;
  }
  bool stripped = ExtractBaseSubject(e->mSubject, aOut);
  aWasRe = stripped || ((e->mFlags & nsMsgMessageFlags::HasRe) != 0);
  if (aOut.IsEmpty()) {
    return false;
  }
  // RFC 5256 section 3.5.C: subject comparisons are case-insensitive.
  ToLowerCase(aOut);
  return true;
}

static void
PruneEmptyContainers(Container* aParent)
{
  Container* prev = nullptr;
  Container* c = aParent->child;
  while (c) {
    Container* next = c->next;
    PruneEmptyContainers(c);

    if (c->IsDummy() && !c->child) {
      // Empty container with no children: remove it.
      if (prev) {
        prev->next = next;
      } else {
        aParent->child = next;
      }
      c->parent = nullptr;
      c->next = nullptr;
      c = next;
      continue;
    }

    if (c->IsDummy() && c->child &&
        (aParent->parent != nullptr || c->child->next == nullptr)) {
      // Promote children unless promoting multiple children to root set.
      Container* kids = c->child;
      Container* lastKid = kids;
      while (lastKid) {
        lastKid->parent = aParent;
        if (!lastKid->next) {
          break;
        }
        lastKid = lastKid->next;
      }
      lastKid->next = next;
      if (prev) {
        prev->next = kids;
      } else {
        aParent->child = kids;
      }
      c->child = nullptr;
      c->parent = nullptr;
      c->next = nullptr;
      prev = lastKid;
      c = next;
      continue;
    }

    prev = c;
    c = next;
  }
}

struct ContainerArena
{
  static constexpr size_t kBlockSize = 1024;
  struct Block
  {
    Container items[kBlockSize];
    size_t used;
    Block* next;

    Block() : used(0), next(nullptr) {}
  };

  Block* head;

  ContainerArena() : head(nullptr) {}

  ~ContainerArena()
  {
    Block* b = head;
    while (b) {
      Block* next = b->next;
      delete b;
      b = next;
    }
  }

  Container* Alloc()
  {
    if (!head || head->used >= kBlockSize) {
      Block* b = new Block();
      b->next = head;
      head = b;
    }
    return &head->items[head->used++];
  }
};

static void
GatherSubjects(Container* aRoot, ContainerArena& aArena, bool aThreadWithoutRe)
{
  nsDataHashtable<nsCStringHashKey, Container*> subjectTable;

  struct RootSubject
  {
    Container* node;
    nsCString baseSubject;
    bool isRe;
  };
  nsTArray<RootSubject> rootSubjects;
  nsDataHashtable<nsPtrHashKey<Container>, size_t> nodeToSubj;
  for (Container* r = aRoot->child; r; r = r->next) {
    RootSubject rs;
    rs.node = r;
    rs.isRe = false;
    if (FindSubtreeSubject(r, rs.baseSubject, rs.isRe)) {
      nodeToSubj.Put(r, rootSubjects.Length());
      rootSubjects.AppendElement(rs);
    }
  }

  // First pass: populate subject table with best root for each subject.
  for (size_t i = 0; i < rootSubjects.Length(); i++) {
    Container* r = rootSubjects[i].node;
    const nsCString& subj = rootSubjects[i].baseSubject;
    bool isRe = rootSubjects[i].isRe;

    Container* old = subjectTable.Get(subj);
    if (!old) {
      subjectTable.Put(subj, r);
      continue;
    }
    if (r->IsDummy() && !old->IsDummy()) {
      subjectTable.Put(subj, r);
      continue;
    }
    if (!old->IsDummy() && !r->IsDummy() && !isRe) {
      size_t oldIdx = 0;
      if (nodeToSubj.Get(old, &oldIdx) && rootSubjects[oldIdx].isRe) {
        subjectTable.Put(subj, r);
      }
    }
  }

  // Second pass: merge containers sharing a subject.
  Container* prev = nullptr;
  Container* r = aRoot->child;
  while (r) {
    Container* next = r->next;
    size_t idx = 0;
    if (!nodeToSubj.Get(r, &idx)) {
      prev = r;
      r = next;
      continue;
    }
    const nsCString& subj = rootSubjects[idx].baseSubject;
    bool isRe = rootSubjects[idx].isRe;
    if (!aThreadWithoutRe && !r->IsDummy() && !isRe) {
      prev = r;
      r = next;
      continue;
    }
    Container* target = subjectTable.Get(subj);
    if (!target || target == r) {
      prev = r;
      r = next;
      continue;
    }

    // Remove r from root list.
    if (prev) {
      prev->next = next;
    } else {
      aRoot->child = next;
    }
    r->parent = nullptr;
    r->next = nullptr;

    if (r->IsDummy() && target->IsDummy()) {
      // Append r's children to target.
      while (r->child) {
        Container* kid = r->child;
        target->AddChild(kid);
      }
    } else if (target->IsDummy()) {
      target->AddChild(r);
    } else if (r->IsDummy()) {
      // Should not happen because pass 1 prefers dummies, handle safely.
      while (r->child) {
        Container* kid = r->child;
        target->AddChild(kid);
      }
    } else {
      size_t targetIdx = 0;
      bool targetIsRe = false;
      if (nodeToSubj.Get(target, &targetIdx)) {
        targetIsRe = rootSubjects[targetIdx].isRe;
      }
      if (!targetIsRe && isRe) {
        target->AddChild(r);
      } else {
        // Transform target into a dummy container in-place, matching Grendel:
        // move target's entry and children into newc so target stays at depth 0
        // and subjectTable continues pointing to it.
        Container* newc = aArena.Alloc();
        newc->entry = target->entry;
        newc->child = target->child;
        for (Container* tail = newc->child; tail; tail = tail->next) {
          tail->parent = newc;
        }

        target->entry = nullptr;
        target->child = r;
        r->parent = target;
        r->next = newc;
        newc->parent = target;
        newc->next = nullptr;
      }
    }

    r = next;
  }
}

static void
FlattenSubtree(Container* aNode,
               nsMsgKey aThreadKey,
               nsMsgKey aParentKey,
               SummaryList* aThreadList,
               uint32_t& aUnreadCount,
               uint32_t& aNewestDate)
{
  nsMsgKey nextParent = aParentKey;
  if (aNode->entry) {
    SummaryEntry* e = aNode->entry;
    e->mThreadId = aThreadKey;
    e->mThreadParent = aParentKey;
    aThreadList->Add(e);
    if (!(e->mFlags & nsMsgMessageFlags::Read)) {
      aUnreadCount++;
    }
    if (e->mDateSec > aNewestDate) {
      aNewestDate = e->mDateSec;
    }
    nextParent = e->GetKey();
  }
  for (Container* c = aNode->child; c; c = c->next) {
    FlattenSubtree(c, aThreadKey, nextParent, aThreadList, aUnreadCount, aNewestDate);
  }
}

static SummaryEntry*
FindFirstRealEntry(Container* aNode)
{
  if (aNode->entry) {
    return aNode->entry;
  }
  for (Container* c = aNode->child; c; c = c->next) {
    SummaryEntry* e = FindFirstRealEntry(c);
    if (e) {
      return e;
    }
  }
  return nullptr;
}

} // anonymous namespace

static void
IndexMessageId(nsDataHashtable<nsCStringHashKey, SummaryEntry*>& aTable,
               SummaryEntry* aEntry)
{
  if (!aEntry || aEntry->mMessageId.IsEmpty()) {
    return;
  }
  nsAutoCString normId;
  NormalizeMessageId(aEntry->mMessageId, normId);
  if (!normId.IsEmpty() && !aTable.Get(normId)) {
    aTable.Put(normId, aEntry);
  }
}

bool
nsMsgDatabase::ThreadSingleEntry(SummaryEntry* aEntry)
{
  if (!aEntry || m_threadsDirty) {
    return false;
  }

  // O(1) incremental attachment for live incoming headers so IMAP downloads
  // don't trigger an O(N^2) RebuildThreads() on every message.
  nsTArray<nsCString> refs;
  ParseReferences(aEntry->mReferences, refs);
  SummaryEntry* parent = nullptr;
  for (int32_t i = static_cast<int32_t>(refs.Length()) - 1; i >= 0; i--) {
    SummaryEntry* candidate = m_msgIdToEntry.Get(refs[i]);
    if (candidate && candidate != aEntry) {
      parent = candidate;
      break;
    }
  }

  nsMsgKey key = aEntry->GetKey();
  if (parent) {
    nsMsgKey threadId = parent->mThreadId;
    aEntry->mThreadId = threadId;
    aEntry->mThreadParent = parent->GetKey();
    RefPtr<SummaryList> threadList;
    if (!m_threadEntries.Get(threadId, getter_AddRefs(threadList)) || !threadList) {
      threadList = new SummaryList();
      m_threadEntries.Put(threadId, threadList);
    }
    threadList->Add(aEntry);
  } else {
    aEntry->mThreadId = key;
    aEntry->mThreadParent = nsMsgKey_None;
    RefPtr<SummaryList> threadList = new SummaryList();
    threadList->Add(aEntry);
    m_threadEntries.Put(key, threadList);
  }

  IndexMessageId(m_msgIdToEntry, aEntry);
  return true;
}

void
nsMsgDatabase::EnsureThreadsBuilt()
{
  if (m_threadsDirty) {
    RebuildThreads();
  }
}

nsresult
nsMsgDatabase::RebuildThreads()
{
  m_threadsDirty = false;
  m_cachedThread = nullptr;
  m_cachedThreadId = nsMsgKey_None;
  m_msgIdToEntry.Clear();
  if (!m_headers) {
    return NS_OK;
  }

  m_threadEntries.Clear();

  uint32_t count = m_headers->GetCount();
  if (count == 0) {
    return NS_OK;
  }

  ContainerArena arena;
  nsDataHashtable<nsCStringHashKey, Container*> idTable;
  uint32_t bogusIdCount = 0;
  nsTArray<nsCString> refs;

  // Step 1: Build containers and link references.
  for (uint32_t i = 0; i < count; i++) {
    SummaryEntry* e = m_headers->GetAt(i);
    if (!e) {
      continue;
    }

    nsCString msgId;
    if (e->mMessageId.IsEmpty()) {
      msgId.AssignLiteral("<No-id:");
      msgId.AppendInt(e->GetKey());
      msgId.Append('>');
    } else {
      NormalizeMessageId(e->mMessageId, msgId);
    }

    Container* c = idTable.Get(msgId);
    if (c) {
      if (c->entry) {
        msgId.AssignLiteral("<Bogus-id:");
        msgId.AppendInt(bogusIdCount++);
        msgId.Append('>');
        c = nullptr;
      } else {
        c->entry = e;
      }
    }
    if (!c) {
      c = arena.Alloc();
      c->entry = e;
      idTable.Put(msgId, c);
    }

    ParseReferences(e->mReferences, refs);
    Container* parentRef = nullptr;
    for (size_t j = 0; j < refs.Length(); j++) {
      Container* ref = idTable.Get(refs[j]);
      if (!ref) {
        ref = arena.Alloc();
        idTable.Put(refs[j], ref);
      }
      if (parentRef && ref->parent == nullptr && parentRef != ref &&
          !parentRef->FindChild(ref) && !ref->FindChild(parentRef)) {
        parentRef->AddChild(ref);
      }
      parentRef = ref;
    }

    if (parentRef && parentRef != c && !c->FindChild(parentRef)) {
      parentRef->AddChild(c);
    } else if (!parentRef && c->parent) {
      c->UnlinkFromParent();
    }
  }

  // Step 2: Find root set and discard idTable.
  Container root;
  for (auto iter = idTable.Iter(); !iter.Done(); iter.Next()) {
    Container* c = iter.Data();
    if (!c->parent) {
      c->parent = &root;
      c->next = root.child;
      root.child = c;
    }
  }
  idTable.Clear();

  // Step 3: Prune empty containers.
  PruneEmptyContainers(&root);
  root.ReverseChildren();

  // Step 4: Group root set by subject.
  if (!UseStrictThreading()) {
    GatherSubjects(&root, arena, ThreadBySubjectWithoutRe());
  }

  // Step 5: Materialize SummaryList threads from root set.
  for (Container* r = root.child; r; r = r->next) {
    SummaryEntry* firstReal = FindFirstRealEntry(r);
    if (!firstReal) {
      continue;
    }
    nsMsgKey threadKey = firstReal->GetKey();
    RefPtr<SummaryList> threadList = new SummaryList();
    uint32_t unreadCount = 0;
    uint32_t newestDate = 0;

    FlattenSubtree(r, threadKey, nsMsgKey_None, threadList, unreadCount, newestDate);
    m_threadEntries.Put(threadKey, threadList);
  }

  for (uint32_t i = 0; i < count; i++) {
    IndexMessageId(m_msgIdToEntry, m_headers->GetAt(i));
  }

  return NS_OK;
}
