// Host test for data/pages.js: the ZIP writer and reader used to build page
// books (CBZ) in the browser, the page order, and unpacking RAR, 7z and tar
// with the libarchive build in data/libarchive. Run: node test/page_books.cjs
// With an output path it also writes a sample CBZ for checking elsewhere.
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');
const PageBooks = require('../data/pages.js');

// CRC-32 of "123456789" is the standard check value.
assert.strictEqual(PageBooks.crc32(new TextEncoder().encode('123456789')), 0xCBF43926);

const files = [
    { name: '0001.jpg', data: new Uint8Array([0xFF, 0xD8, 1, 2, 3, 0xFF, 0xD9]) },
    { name: '0002.jpg', data: new Uint8Array(70000).map((_, i) => i & 255) },
    { name: '0003.jpg', data: new Uint8Array([]) },
];
const parts = PageBooks.zipStore(files);
const bytes = Buffer.concat(parts.map((part) => Buffer.from(part instanceof ArrayBuffer ? new Uint8Array(part) : part)));
const buffer = bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.length);
const entries = PageBooks.zipEntries(buffer);
assert.deepStrictEqual(entries.map((e) => e.name), files.map((f) => f.name));
entries.forEach((entry, i) => {
    assert.strictEqual(entry.method, 0);
    assert.strictEqual(entry.size, files[i].data.length);
    assert.deepStrictEqual(Array.from(entry.data), Array.from(files[i].data));
});

const names = ['p10.jpg', 'p2.jpg', 'P1.jpg', 'p02b.jpg'];
assert.deepStrictEqual(names.sort(PageBooks.naturalCompare), ['P1.jpg', 'p2.jpg', 'p02b.jpg', 'p10.jpg']);
assert.ok(PageBooks.isPageBook('Book.PDF') && PageBooks.isPageBook('a.cbz') && !PageBooks.isPageBook('a.epub'));
assert.throws(() => PageBooks.zipEntries(new ArrayBuffer(100)), /not a ZIP/);

if (process.argv[2]) fs.writeFileSync(path.resolve(process.argv[2]), bytes);

// ---- RAR, 7z and tar ----

const gunzip = (name) => zlib.gunzipSync(fs.readFileSync(path.join(__dirname, '../data/libarchive', name)));
const wasmBinary = gunzip('libarchive.wasm.gz');
const glue = { exports: {} };
new Function('module', 'exports', 'require', '__filename', '__dirname', gunzip('libarchive.js.gz').toString())(
    glue, glue.exports, require, __filename, __dirname);
const unpack = async (data, wanted = () => true) => PageBooks.unpack(await glue.exports({ wasmBinary }), data, wanted);
const fixture = (name) => fs.readFileSync(path.join(__dirname, 'page_books', name));

// A stored RAR4 from [{name (Buffer), data, flags}].
function makeRar(entries, mainFlags = 0) {
    const block = (b) => { b.writeUInt16LE(PageBooks.crc32(b.subarray(2)) & 0xFFFF, 0); return b; };
    const main = Buffer.alloc(13);
    main[2] = 0x73;
    main.writeUInt16LE(mainFlags, 3);
    main.writeUInt16LE(13, 5);
    const out = [Buffer.from('526172211a0700', 'hex'), block(main)];
    for (const { name, data, flags = 0 } of entries) {
        const head = Buffer.alloc(32 + name.length);
        head[2] = 0x74;
        head.writeUInt16LE(0x8000 | flags, 3);
        head.writeUInt16LE(head.length, 5);
        head.writeUInt32LE(data.length, 7);
        head.writeUInt32LE(data.length, 11);
        head[15] = 2;
        head.writeUInt32LE(PageBooks.crc32(data), 16);
        head.writeUInt32LE(0x5A000000, 20);
        head[24] = 20;
        head[25] = 0x30;
        head.writeUInt16LE(name.length, 26);
        head.writeUInt32LE(0x20, 28);
        name.copy(head, 32);
        out.push(block(head), data);
    }
    const end = Buffer.alloc(7);
    end[2] = 0x7B;
    end.writeUInt16LE(0x4000, 3);
    end.writeUInt16LE(7, 5);
    return Buffer.concat([...out, block(end)]);
}

(async () => {
    // The first bytes decide, not the extension.
    assert.strictEqual(PageBooks.archiveKind('a.cbr', bytes), 'zip');
    assert.strictEqual(PageBooks.archiveKind('a.cbz', fixture('v4.rar')), 'rar');
    assert.strictEqual(PageBooks.archiveKind('a.cbr', fixture('v5.rar')), 'rar');
    assert.strictEqual(PageBooks.archiveKind('a.cb7', fixture('lzma2.7z')), '7z');
    for (const name of ['a.CBR', 'a.rar', 'a.cb7', 'a.7z', 'a.cbt']) assert.ok(PageBooks.isPageBook(name), name);

    // The three fixtures hold the same image and text, compressed.
    const contents = async (name) => (await unpack(fixture(name), (file) => /\.(png|md)$/.test(file))).map((f) => [f.name, Buffer.from(f.data).toString('hex')]);
    const expected = await contents('lzma2.7z');
    assert.strictEqual(expected.length, 2);
    assert.deepStrictEqual(await contents('v4.rar'), expected);
    assert.deepStrictEqual(await contents('v5.rar'), expected);

    const jpeg = (n) => Buffer.from([0xFF, 0xD8, 0xFF, n]);
    const pages = [['10.jpg', 10], ['2.jpg', 2], ['notes.txt', 0]].map(([name, n]) => ({ name: Buffer.from(name), data: jpeg(n) }));
    assert.deepStrictEqual((await unpack(makeRar(pages), PageBooks.imageType)).map((f) => [f.name, f.data[3]]), [['2.jpg', 2], ['10.jpg', 10]]);

    // Shift-JIS names cannot be read: pages are found by content, kept in order.
    const folder = Buffer.from('91e6318c625c', 'hex');
    const old = [3, 1, 2].map((n) => ({ name: Buffer.concat([folder, Buffer.from(n + '.jpg')]), data: jpeg(n) }));
    old.push({ name: Buffer.concat([folder, Buffer.from('a.txt')]), data: Buffer.from('text') });
    assert.deepStrictEqual((await unpack(makeRar(old), PageBooks.imageType)).map((f) => f.data[3]), [3, 1, 2]);

    // Failures are reported instead of making a book with missing pages.
    await assert.rejects(unpack(fixture('v4-encrypted.rar')), /password protected/);
    await assert.rejects(unpack(makeRar(pages.map((p, i) => ({ ...p, flags: i ? 0x10 : 0 })), 8)), /older "solid" RAR/);
    await assert.rejects(unpack(Buffer.from('not an archive at all')), /not a comic archive/);
    // Cut off inside a page. (A RAR cut exactly between two files cannot be
    // told from a whole one: older RARs have no end marker.)
    for (const [name, length] of [['v4.rar', 500], ['v5.rar', 500], ['lzma2.7z', 300]]) {
        await assert.rejects(unpack(fixture(name).subarray(0, length)), /damaged/, name);
    }
    console.log('page_books: ok');
})().catch((e) => { console.error(e); process.exit(1); });
