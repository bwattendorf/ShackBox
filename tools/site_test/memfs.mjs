// An in-memory stand-in for the browser's File System Access API (the parts
// site/install/js/card.js uses), for the tests. Errors carry the DOMException names
// the browser uses: NotFoundError, TypeMismatchError.
const err = (name, msg) => Object.assign(new Error(msg), { name });

class MemoryFile {
  constructor(name) { this.kind = 'file'; this.name = name; this.data = new Uint8Array(0); this.writes = 0; }
  async getFile() { const d = this.data; return { size: d.length, arrayBuffer: async () => d.slice().buffer }; }
  async createWritable() {
    const chunks = [];
    return {
      write: async (d) => { chunks.push(new Uint8Array(d)); },
      close: async () => {
        const n = chunks.reduce((s, c) => s + c.length, 0), out = new Uint8Array(n);
        let at = 0;
        for (const c of chunks) { out.set(c, at); at += c.length; }
        this.data = out; this.writes++;
      },
      abort: async () => {},
    };
  }
}

export class MemoryDir {
  constructor(name) { this.kind = 'directory'; this.name = name; this.entries = new Map(); }
  async getDirectoryHandle(name, { create = false } = {}) {
    const key = name.toUpperCase();                      // FAT: names are not case-sensitive
    const e = this.entries.get(key);
    if (e) { if (e.kind !== 'directory') throw err('TypeMismatchError', name); return e; }
    if (!create) throw err('NotFoundError', name);
    const d = new MemoryDir(name); this.entries.set(key, d); return d;
  }
  async getFileHandle(name, { create = false } = {}) {
    const key = name.toUpperCase();
    const e = this.entries.get(key);
    if (e) { if (e.kind !== 'file') throw err('TypeMismatchError', name); return e; }
    if (!create) throw err('NotFoundError', name);
    const f = new MemoryFile(name); this.entries.set(key, f); return f;
  }
  async removeEntry(name) {
    const key = name.toUpperCase();
    const e = this.entries.get(key);
    if (!e) throw err('NotFoundError', name);
    if (e.kind !== 'file') throw err('InvalidModificationError', name);   // not recursive
    this.entries.delete(key);
  }
  node(rel) {
    let n = this;
    for (const p of rel.split('/')) { n = n && n.entries ? n.entries.get(p.toUpperCase()) : undefined; }
    return n;
  }
  read(rel) { const n = this.node(rel); return n && n.kind === 'file' ? n.data : null; }
  list(prefix = '') {
    let out = [];
    for (const e of this.entries.values()) {
      const p = prefix + e.name;
      out = e.kind === 'file' ? out.concat([p]) : out.concat(e.list(p + '/'));
    }
    return out.sort();
  }
}
