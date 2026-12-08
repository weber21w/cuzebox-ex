/* Optional UZFILES1 UZE dependency. The library verifies the whole-file hash
 * before calling this installer. Existing raw dependencies are untouched. */
Module.installBundledFiles = function(bytes, directory) {
  const base = 61952;
  const magic = [85,90,70,73,76,69,83,49];
  if (bytes.length < base + 12 || !magic.every((b,i) => bytes[base+i] === b)) return 0;
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const count = view.getUint16(base+8,true);
  if (!count || count > 512 || view.getUint16(base+10,true) !== 0 ||
      view.getUint32(405,true) !== bytes.length-base) throw new Error('Invalid bundled SD directory.');
  let offset = base+12;
  const entries = [], names = new Set();
  for (let i=0;i<count;i++) {
    if (offset+16 > bytes.length) throw new Error('Truncated bundled SD directory.');
    const raw = bytes.subarray(offset,offset+12);
    const end = raw.indexOf(0);
    if (end >= 0 && raw.subarray(end).some(b=>b!==0)) throw new Error('Invalid bundled filename.');
    const name = String.fromCharCode(...raw.subarray(0,end<0?12:end));
    const size = view.getUint32(offset+12,true);
    offset += 16;
    if (!/^[A-Z0-9_]{1,8}\.[A-Z0-9_]{1,3}$/.test(name) || names.has(name) ||
        size > bytes.length-offset) throw new Error('Invalid bundled SD file.');
    names.add(name);entries.push({name,offset,size});offset+=size;
  }
  if (offset !== bytes.length) throw new Error('Invalid bundled SD length.');
  for (const entry of entries)
    Module.FS.writeFile(directory+'/'+entry.name, bytes.subarray(entry.offset,entry.offset+entry.size));
  return count;
};
