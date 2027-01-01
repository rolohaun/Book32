// Page books for the eReader: PDFs and comic archives (CBZ/ZIP, CBR/RAR,
// CB7/7z and CBT/tar) are turned into a CBZ of grayscale baseline JPEGs in the browser before upload, sized
// for the device (twice its screen, so zooming in stays sharp). The device
// then only ever decodes simple JPEGs. PDFs are drawn with pdf.js, and RAR, 7z
// and tar archives are unpacked with libarchive; both are stored on the device
// (/pdfjs, /libarchive) so this works without internet.

const PageBooks = (() => {
    const IMAGE_TYPES = { jpg: 'image/jpeg', jpeg: 'image/jpeg', png: 'image/png', webp: 'image/webp',
                          gif: 'image/gif', bmp: 'image/bmp', avif: 'image/avif' };
    const JPEG_QUALITY = 0.78;
    const PAGE_BOOK_NAME = /\.(pdf|cbz|zip|cbr|rar|cb7|7z|cbt)$/i;

    // ---- ZIP ----

    const CRC_TABLE = (() => {
        const table = new Uint32Array(256);
        for (let n = 0; n < 256; n++) {
            let c = n;
            for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
            table[n] = c >>> 0;
        }
        return table;
    })();

    function crc32(bytes) {
        let crc = 0xFFFFFFFF;
        for (let i = 0; i < bytes.length; i++) crc = CRC_TABLE[(crc ^ bytes[i]) & 0xFF] ^ (crc >>> 8);
        return (crc ^ 0xFFFFFFFF) >>> 0;
    }

    // An uncompressed ZIP (JPEGs don't compress further) from [{name, data}].
    // Returns the parts to put in a Blob, so large books are never copied
    // into one array.
    function zipStore(files) {
        const parts = [], central = [];
        let offset = 0;
        for (const file of files) {
            const name = new TextEncoder().encode(file.name);
            const crc = crc32(file.data);
            const local = new DataView(new ArrayBuffer(30));
            local.setUint32(0, 0x04034b50, true);
            local.setUint16(4, 20, true);
            local.setUint32(14, crc, true);
            local.setUint32(18, file.data.length, true);
            local.setUint32(22, file.data.length, true);
            local.setUint16(26, name.length, true);
            parts.push(local.buffer, name, file.data);
            const entry = new DataView(new ArrayBuffer(46));
            entry.setUint32(0, 0x02014b50, true);
            entry.setUint16(4, 20, true);
            entry.setUint16(6, 20, true);
            entry.setUint32(16, crc, true);
            entry.setUint32(20, file.data.length, true);
            entry.setUint32(24, file.data.length, true);
            entry.setUint16(28, name.length, true);
            entry.setUint32(42, offset, true);
            central.push(entry.buffer, name);
            offset += 30 + name.length + file.data.length;
        }
        const centralSize = central.reduce((sum, part) => sum + part.byteLength, 0);
        const end = new DataView(new ArrayBuffer(22));
        end.setUint32(0, 0x06054b50, true);
        end.setUint16(8, files.length, true);
        end.setUint16(10, files.length, true);
        end.setUint32(12, centralSize, true);
        end.setUint32(16, offset, true);
        return [...parts, ...central, end.buffer];
    }

    // The entries of a ZIP: [{name, method, data (compressed), size}].
    function zipEntries(buffer) {
        const view = new DataView(buffer);
        let end = -1;
        for (let i = buffer.byteLength - 22; i >= Math.max(0, buffer.byteLength - 65557); i--) {
            if (view.getUint32(i, true) === 0x06054b50) { end = i; break; }
        }
        if (end < 0) throw new Error('This is not a ZIP or CBZ file.');
        const count = view.getUint16(end + 10, true);
        let position = view.getUint32(end + 16, true);
        const entries = [];
        for (let i = 0; i < count; i++) {
            if (view.getUint32(position, true) !== 0x02014b50) throw new Error('The archive is damaged.');
            const method = view.getUint16(position + 10, true);
            const compressed = view.getUint32(position + 20, true);
            const size = view.getUint32(position + 24, true);
            const nameLength = view.getUint16(position + 28, true);
            const extraLength = view.getUint16(position + 30, true);
            const commentLength = view.getUint16(position + 32, true);
            const localOffset = view.getUint32(position + 42, true);
            const name = new TextDecoder().decode(new Uint8Array(buffer, position + 46, nameLength));
            const dataStart = localOffset + 30 + view.getUint16(localOffset + 26, true) + view.getUint16(localOffset + 28, true);
            entries.push({ name, method, size, data: new Uint8Array(buffer, dataStart, compressed) });
            position += 46 + nameLength + extraLength + commentLength;
        }
        return entries;
    }

    async function inflate(entry) {
        if (entry.method === 0) return entry.data;
        if (entry.method !== 8) throw new Error(`${entry.name}: unsupported compression.`);
        if (typeof DecompressionStream === 'undefined') throw new Error('This browser cannot open ZIP files; try a current Chrome, Edge, Firefox or Safari.');
        const stream = new Blob([entry.data]).stream().pipeThrough(new DecompressionStream('deflate-raw'));
        return new Uint8Array(await new Response(stream).arrayBuffer());
    }

    // ---- RAR, 7z and tar (libarchive, compiled to WebAssembly) ----

    // What an archive really is: comics often carry the wrong extension (many
    // .cbr files are ZIPs), so its first bytes decide, then its name.
    function archiveKind(name, bytes) {
        const starts = (...signature) => signature.every((value, i) => bytes[i] === value);
        if (starts(0x50, 0x4B)) return 'zip';
        if (starts(0x52, 0x61, 0x72, 0x21, 0x1A, 0x07)) return 'rar';
        if (starts(0x37, 0x7A, 0xBC, 0xAF, 0x27, 0x1C)) return '7z';
        return /\.(cbz|zip)$/i.test(name) ? 'zip' : 'other';
    }

    function unpackError(message) {
        if (/encrypt|passphrase|password/i.test(message)) return new Error('This archive is password protected.');
        if (/solid archive support/i.test(message)) {
            return new Error('This is an older "solid" RAR, which cannot be opened here. Extract it and upload the pages as a ZIP.');
        }
        return new Error(`The archive is damaged or not supported${message ? ` (${message})` : ''}.`);
    }

    // The image type of a file whose name cannot be read, from its first bytes.
    function sniffImage(bytes) {
        const text = String.fromCharCode(...bytes.subarray(0, 12));
        if (text.startsWith('\xFF\xD8\xFF')) return 'jpg';
        if (text.startsWith('\x89PNG')) return 'png';
        if (text.startsWith('RIFF') && text.endsWith('WEBP')) return 'webp';
        if (text.startsWith('GIF8')) return 'gif';
        return '';
    }

    // The files of an archive whose names pass `wanted`, in page order:
    // [{name, data}]. `module` is a fresh libarchive instance.
    // progress(count) after each file.
    async function unpack(module, bytes, wanted, progress = () => {}) {
        const newMemory = module.cwrap('archive_read_new_memory', 'number', ['number', 'number', 'string']);
        const nextEntry = module.cwrap('archive_read_next_entry', 'number', ['number']);
        const entrySize = module.cwrap('archive_entry_size', 'number', ['number']);
        const entryName = module.cwrap('archive_entry_pathname_utf8', 'string', ['number']);
        const readData = module.cwrap('archive_read_data', 'number', ['number', 'number', 'number']);
        const errorString = module.cwrap('archive_error_string', 'string', ['number']);
        const hasEncrypted = module.cwrap('archive_read_has_encrypted_entries', 'number', ['number']);

        const input = module._malloc(bytes.length);
        if (!input) throw new Error('This archive is too large for the browser.');
        module.HEAP8.set(bytes, input);
        const archive = newMemory(input, bytes.length, null);
        if (!archive) throw new Error('This is not a comic archive (CBZ, CBR, CB7 or CBT).');
        // Encrypted RARs can leave an unrelated message, so ask for the flag.
        const failure = () => unpackError(hasEncrypted(archive) > 0 ? 'encrypted' : errorString(archive));

        const files = [];
        let count = 0, unnamed = false;
        for (;;) {
            const entry = nextEntry(archive);
            if (!entry) {
                // Zero is the end of the archive, or an error.
                if (errorString(archive) || !count) throw failure();
                break;
            }
            count++;
            const size = entrySize(entry);
            let name = entryName(entry) || '';
            if (!size || (name && !wanted(name))) continue;
            const output = module._malloc(size);
            if (!output) throw new Error('This archive is too large for the browser.');
            // A cut-off archive can return fewer bytes without an error.
            if (readData(archive, output, size) !== size) throw failure();
            const data = new Uint8Array(module.HEAP8.buffer, output, size).slice();
            module._free(output);
            if (!name) {
                // Older archives can have names in an unknown character set.
                name = `${count}.${sniffImage(data)}`;
                if (!wanted(name)) continue;
                unnamed = true;
            }
            files.push({ name, data });
            progress(files.length);
            await new Promise((resolve) => setTimeout(resolve));  // let the page redraw
        }
        // Without all the names, the archive's own order is the best guess.
        return unnamed ? files : files.sort((a, b) => naturalCompare(a.name, b.name));
    }

    let libarchiveLoading = null;
    function loadLibarchive() {
        libarchiveLoading = libarchiveLoading || (async () => {
            const [, binary] = await Promise.all([
                new Promise((resolve, reject) => {
                    const script = document.createElement('script');
                    script.src = '/libarchive/libarchive.js';
                    script.onload = resolve;
                    script.onerror = reject;
                    document.head.appendChild(script);
                }),
                fetch('/libarchive/libarchive.wasm').then((response) => {
                    if (!response.ok) throw new Error(response.status);
                    return response.arrayBuffer();
                }),
            ]);
            return binary;
        })().catch(() => {
            libarchiveLoading = null;
            throw new Error('Could not load the archive reader from the device.');
        });
        return libarchiveLoading;
    }

    // "page2" before "page10".
    function naturalCompare(a, b) {
        return a.localeCompare(b, undefined, { numeric: true, sensitivity: 'base' });
    }

    function imageType(name) {
        const base = name.split('/').pop();
        if (!base || base.startsWith('.') || name.startsWith('__MACOSX/')) return null;
        return IMAGE_TYPES[base.split('.').pop().toLowerCase()] || null;
    }

    // ---- Pages ----

    // Draws a source onto a gray canvas fitted inside the target and encodes
    // a baseline JPEG (what browsers' canvas encoders produce). Images are
    // only ever shrunk; PDF pages (vectors) are drawn at the full target size.
    async function encodePage(draw, sourceWidth, sourceHeight, target, enlarge = false) {
        const fit = Math.min(target.width / sourceWidth, target.height / sourceHeight);
        const scale = enlarge ? fit : Math.min(fit, 1);
        const width = Math.max(1, Math.round(sourceWidth * scale));
        const height = Math.max(1, Math.round(sourceHeight * scale));
        const canvas = document.createElement('canvas');
        canvas.width = width;
        canvas.height = height;
        const context = canvas.getContext('2d', { willReadFrequently: true });
        context.fillStyle = '#fff';
        context.fillRect(0, 0, width, height);
        context.imageSmoothingQuality = 'high';
        await draw(context, width, height);
        const image = context.getImageData(0, 0, width, height);
        const pixels = image.data;
        for (let i = 0; i < pixels.length; i += 4) {
            const gray = (pixels[i] * 77 + pixels[i + 1] * 150 + pixels[i + 2] * 29) >> 8;
            pixels[i] = pixels[i + 1] = pixels[i + 2] = gray;
        }
        context.putImageData(image, 0, 0);
        const blob = await new Promise((resolve) => canvas.toBlob(resolve, 'image/jpeg', JPEG_QUALITY));
        if (!blob) throw new Error('The browser could not encode a page.');
        return new Uint8Array(await blob.arrayBuffer());
    }

    let pdfjsLoading = null;
    function loadPdfJs() {
        if (window.pdfjsLib) return Promise.resolve(window.pdfjsLib);
        pdfjsLoading = pdfjsLoading || new Promise((resolve, reject) => {
            const script = document.createElement('script');
            script.src = '/pdfjs/pdf.min.js';
            script.onload = () => {
                window.pdfjsLib.GlobalWorkerOptions.workerSrc = '/pdfjs/pdf.worker.min.js';
                resolve(window.pdfjsLib);
            };
            script.onerror = () => { pdfjsLoading = null; reject(new Error('Could not load the PDF reader from the device.')); };
            document.head.appendChild(script);
        });
        return pdfjsLoading;
    }

    async function pdfPages(file, target, progress) {
        const pdfjs = await loadPdfJs();
        const pdf = await pdfjs.getDocument({
            data: new Uint8Array(await file.arrayBuffer()),
            isEvalSupported: false,  // pdf.js 3.x: no code from font data (CVE-2024-4367)
            // Character maps for PDFs whose CJK fonts aren't embedded; only
            // fetched when such a PDF is opened, and only with internet.
            cMapUrl: 'https://cdnjs.cloudflare.com/ajax/libs/pdf.js/3.11.174/cmaps/',
            cMapPacked: true,
        }).promise;
        const pages = [];
        for (let number = 1; number <= pdf.numPages; number++) {
            progress(number - 1, pdf.numPages);
            const page = await pdf.getPage(number);
            const base = page.getViewport({ scale: 1 });
            const data = await encodePage(async (context, width) => {
                const viewport = page.getViewport({ scale: width / base.width });
                await page.render({ canvasContext: context, viewport, background: '#fff' }).promise;
            }, base.width, base.height, target, true);
            page.cleanup();
            pages.push(data);
        }
        await pdf.destroy();
        return pages;
    }

    async function archivePages(file, target, progress) {
        const buffer = await file.arrayBuffer();
        const bytes = new Uint8Array(buffer);
        let entries;
        if (archiveKind(file.name, bytes) === 'zip') {
            entries = zipEntries(buffer).filter((entry) => entry.size > 0 && imageType(entry.name))
                .sort((a, b) => naturalCompare(a.name, b.name));
        } else {
            // A new instance each time: WebAssembly memory never shrinks, so
            // this is what releases a large book's.
            const wasmBinary = await loadLibarchive();
            entries = (await unpack(await window.libarchive({ wasmBinary }), bytes, imageType, (count) => progress(count, 0)))
                .map((entry) => ({ ...entry, method: 0 }));
        }
        if (!entries.length) throw new Error('No JPEG, PNG or WebP pages found in this archive.');
        const pages = [];
        for (let i = 0; i < entries.length; i++) {
            progress(i, entries.length);
            const blob = new Blob([await inflate(entries[i])], { type: imageType(entries[i].name) });
            let bitmap;
            try {
                bitmap = await createImageBitmap(blob);
            } catch (e) {
                throw new Error(`${entries[i].name} could not be read as an image.`);
            }
            pages.push(await encodePage((context, width, height) => context.drawImage(bitmap, 0, 0, width, height),
                                        bitmap.width, bitmap.height, target));
            bitmap.close();
        }
        return pages;
    }

    function isPageBook(name) {
        return PAGE_BOOK_NAME.test(name);
    }

    // file: a PDF or comic archive. target: {width, height} from /api/status.
    // progress(done, total); total is 0 while an archive is being unpacked.
    // Returns a File named "<name>.cbz".
    async function convert(file, target, progress = () => {}) {
        const pages = /\.pdf$/i.test(file.name) ? await pdfPages(file, target, progress)
                                                : await archivePages(file, target, progress);
        progress(pages.length, pages.length);
        const digits = Math.max(4, String(pages.length).length);
        const parts = zipStore(pages.map((data, i) => ({ name: `${String(i + 1).padStart(digits, '0')}.jpg`, data })));
        const name = file.name.replace(PAGE_BOOK_NAME, '') + '.cbz';
        return new File(parts, name, { type: 'application/vnd.comicbook+zip' });
    }

    return { convert, isPageBook, zipStore, zipEntries, crc32, naturalCompare, archiveKind, imageType, unpack };
})();

if (typeof module !== 'undefined') module.exports = PageBooks;
