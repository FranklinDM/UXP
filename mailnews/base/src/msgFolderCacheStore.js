/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

"use strict";

const Cc = Components.classes;
const Ci = Components.interfaces;
const Cr = Components.results;
const Cu = Components.utils;

const WRITE_DELAY_MS = 30 * 1000;
const MODE_RDONLY = 0x01;
const FILE_PERMS = 0o600;

Cu.import("resource://gre/modules/Services.jsm");
Cu.import("resource://gre/modules/XPCOMUtils.jsm");
Cu.import("resource://gre/modules/FileUtils.jsm");

function StringEnumerator(aItems) {
  this._items = aItems;
  this._index = 0;
}
StringEnumerator.prototype = {
  QueryInterface: XPCOMUtils.generateQI([Ci.nsIUTF8StringEnumerator]),
  hasMore: function () {
    return this._index < this._items.length;
  },
  getNext: function () {
    if (!this.hasMore()) {
      throw Cr.NS_ERROR_NOT_AVAILABLE;
    }
    return this._items[this._index++];
  },
};

function FolderCacheElement(aCache, aKey) {
  this._cache = aCache;
  this._key = aKey;
}
FolderCacheElement.prototype = {
  QueryInterface: XPCOMUtils.generateQI([Ci.nsIMsgFolderCacheElement]),

  get key() {
    return this._key;
  },
  set key(aVal) {
    this._key = aVal;
  },

  getStringProperty: function (aProp) {
    if (!this._cache._hasProp(this._key, aProp)) {
      Components.returnCode = Cr.NS_ERROR_FAILURE;
      return "";
    }
    return String(this._cache._data[this._key][aProp]);
  },

  getInt32Property: function (aProp) {
    if (!this._cache._hasProp(this._key, aProp)) {
      Components.returnCode = Cr.NS_ERROR_FAILURE;
      return 0;
    }
    let val = parseInt(this._cache._data[this._key][aProp], 10);
    if (isNaN(val)) {
      Components.returnCode = Cr.NS_ERROR_FAILURE;
      return 0;
    }
    return val;
  },

  getInt64Property: function (aProp) {
    if (!this._cache._hasProp(this._key, aProp)) {
      Components.returnCode = Cr.NS_ERROR_FAILURE;
      return 0;
    }
    let val = parseInt(this._cache._data[this._key][aProp], 10);
    if (isNaN(val)) {
      Components.returnCode = Cr.NS_ERROR_FAILURE;
      return 0;
    }
    return val;
  },

  setStringProperty: function (aProp, aValue) {
    this._cache.setProperty(this._key, aProp, aValue);
  },

  setInt32Property: function (aProp, aValue) {
    this._cache.setProperty(this._key, aProp, String(aValue));
  },

  setInt64Property: function (aProp, aValue) {
    this._cache.setProperty(this._key, aProp, String(aValue));
  },
};

function msgFolderCacheStore() {
  this._data = {};
  this._elements = new Map();
  this._cacheFile = null;
  this._needsSaving = false;
  this._saveAllowed = true;
  this._writeTimer = Cc["@mozilla.org/timer;1"].createInstance(Ci.nsITimer);
  Services.obs.addObserver(this, "profile-before-change", true);
}
msgFolderCacheStore.prototype = {
  QueryInterface: XPCOMUtils.generateQI([
    Ci.nsIObserver,
    Ci.nsISupportsWeakReference,
    Ci.nsIMsgFolderCache,
    Ci.nsIMsgFolderCacheStore,
  ]),
  classID: Components.ID("{bcdca970-3b22-11d3-8d76-0080f58a6617}"),
  _xpcom_factory: XPCOMUtils.generateSingletonFactory(msgFolderCacheStore),

  observe: function (aSubject, aTopic, aData) {
    this.save(this._cacheFile);
    if (aTopic == "profile-before-change") {
      this._saveAllowed = false;
    }
  },

  _markAsChanged: function () {
    if (this._needsSaving || !this._cacheFile || !this._saveAllowed) {
      return;
    }
    this._needsSaving = true;
    this._writeTimer.init(this, WRITE_DELAY_MS, Ci.nsITimer.TYPE_ONE_SHOT);
  },

  _hasProp: function (aKey, aProp) {
    let entry = this._data[aKey];
    return !!(entry && typeof entry === "object" &&
              Object.prototype.hasOwnProperty.call(entry, aProp));
  },

  // nsIMsgFolderCache
  Init: function (aFile) {
    this._cacheFile = aFile;
    this.load(aFile);
  },

  GetCacheElement: function (aKey, aCreateIfMissing) {
    if (!aKey) {
      Components.returnCode = Cr.NS_ERROR_FAILURE;
      return null;
    }
    if (this._elements.has(aKey)) {
      return this._elements.get(aKey);
    }
    let hasData = this._data[aKey] && typeof this._data[aKey] === "object";
    if (!hasData && !aCreateIfMissing) {
      Components.returnCode = Cr.NS_ERROR_FAILURE;
      return null;
    }
    let el = new FolderCacheElement(this, aKey);
    this._elements.set(aKey, el);
    return el;
  },

  removeElement: function (aKey) {
    if (!this._elements.has(aKey) &&
        !Object.prototype.hasOwnProperty.call(this._data, aKey)) {
      Components.returnCode = Cr.NS_ERROR_FAILURE;
      return;
    }
    this._elements.delete(aKey);
    this.removeEntry(aKey);
  },

  clear: function () {
    this._elements.clear();
    this._data = {};
    this._markAsChanged();
  },

  close: function () {
    this.save(this._cacheFile);
  },

  commit: function (aCompress) {
    if (aCompress) {
      this.save(this._cacheFile);
    }
  },

  // nsIMsgFolderCacheStore
  load: function (aFile) {
    this._data = {};
    this._needsSaving = false;
    if (!aFile || !aFile.exists()) {
      return;
    }
    let stream = Cc["@mozilla.org/network/file-input-stream;1"]
                   .createInstance(Ci.nsIFileInputStream);
    let json = Cc["@mozilla.org/dom/json;1"].createInstance(Ci.nsIJSON);
    try {
      stream.init(aFile, MODE_RDONLY, FILE_PERMS, 0);
      let parsed = json.decodeFromStream(stream, stream.available());
      if (parsed && typeof parsed === "object" && !Array.isArray(parsed)) {
        this._data = parsed;
      }
    } catch (e) {
      this._data = {};
    } finally {
      stream.close();
    }
  },

  save: function (aFile) {
    let target = aFile || this._cacheFile;
    if (!target || !this._needsSaving) {
      return;
    }
    this._needsSaving = false;
    this._writeTimer.cancel();

    let fos = null;
    try {
      fos = FileUtils.openSafeFileOutputStream(target);
      let cos = Cc["@mozilla.org/intl/converter-output-stream;1"]
                  .createInstance(Ci.nsIConverterOutputStream);
      cos.init(fos, "UTF-8", 8192, 0);
      cos.writeString(JSON.stringify(this._data));
      cos.flush();
      FileUtils.closeSafeFileOutputStream(fos);
    } catch (e) {
      if (fos && (fos instanceof Ci.nsISafeOutputStream)) {
        try {
          fos.QueryInterface(Ci.nsIOutputStream).close();
        } catch (ex) {}
      }
    }
  },

  getKeys: function () {
    return new StringEnumerator(Object.keys(this._data));
  },

  getPropertyNames: function (aKey) {
    let entry = this._data[aKey];
    if (!entry || typeof entry !== "object") {
      return new StringEnumerator([]);
    }
    return new StringEnumerator(Object.keys(entry));
  },

  getProperty: function (aKey, aProp) {
    if (!this._hasProp(aKey, aProp)) {
      Components.returnCode = Cr.NS_ERROR_FAILURE;
      return "";
    }
    return String(this._data[aKey][aProp]);
  },

  setProperty: function (aKey, aProp, aValue) {
    if (!this._saveAllowed) {
      return;
    }
    if (!this._data[aKey] || typeof this._data[aKey] !== "object") {
      this._data[aKey] = {};
    }
    if (this._data[aKey][aProp] === aValue) {
      return;
    }
    this._data[aKey][aProp] = aValue;
    this._markAsChanged();
  },

  removeProperty: function (aKey, aProp) {
    if (!this._saveAllowed) {
      return;
    }
    let entry = this._data[aKey];
    if (!entry || typeof entry !== "object") {
      return;
    }
    if (Object.prototype.hasOwnProperty.call(entry, aProp)) {
      delete entry[aProp];
      if (Object.keys(entry).length === 0) {
        delete this._data[aKey];
      }
      this._markAsChanged();
    }
  },

  removeEntry: function (aKey) {
    if (!this._saveAllowed) {
      return;
    }
    if (Object.prototype.hasOwnProperty.call(this._data, aKey)) {
      delete this._data[aKey];
      this._markAsChanged();
    }
  },
};

this.NSGetFactory = XPCOMUtils.generateNSGetFactory([msgFolderCacheStore]);
