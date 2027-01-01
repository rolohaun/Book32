let romUploadsSupported = false;
let pageBooksSupported = false;
let pageTarget = { width: 960, height: 1600 };
let lilygoControlsSupported = false;
let metalioControlsSupported = false;
let romMaxBytes = 0;
let romUploading = false;
let romDeleting = false;
let romListRequest = 0;
let musicSupported = false;
let musicBusy = false;

function updateRomControls() {
    const busy = romUploading || romDeleting;
    document.getElementById('rom-file').disabled = busy;
    document.getElementById('rom-upload-button').disabled = busy;
    document.getElementById('rom-refresh-button').disabled = busy;
    document.querySelectorAll('.rom-delete').forEach(button => button.disabled = busy);
}

function showTab(tabId) {
    if (tabId === 'games' && !romUploadsSupported) return;
    if (tabId === 'music' && !musicSupported) return;
    document.querySelectorAll('.tab-content').forEach(el => el.classList.remove('active'));
    document.querySelectorAll('.nav-links button').forEach(el => el.classList.remove('active'));

    document.getElementById(tabId).classList.add('active');
    const navButton = document.querySelector(`.nav-links button[data-tab="${tabId}"]`);
    if (navButton) navButton.classList.add('active');

    // Load data when switching tabs
    if (tabId === 'ereader') {
        fetchBooks();
        getReaderProgress();
    } else if (tabId === 'games') {
        fetchRoms();
    } else if (tabId === 'music') {
        fetchMusic();
    } else if (tabId === 'klipper') {
        switchDeviceApp('Klipper');
    } else if (tabId === 'todo') {
        fetchTodos();
        switchDeviceApp('Todo');
    } else if (tabId === 'settings') {
        getDisplaySettings();
        getSoundSettings();
        getApps();
        getShelfName();
        getLilygoControls();
        getMetalioControls();
    }
}

// === Metalio: light, touch feedback and seven keys ===
function showMetalioWarmth() {
    const w = Number(document.getElementById('metalio-warmth').value);
    document.getElementById('metalio-warmth-label').textContent =
        w <= 20 ? `Cool (${w}%)` : w >= 80 ? `Warm (${w}%)` : w === 50 ? 'Neutral (50%)' : `${w < 50 ? 'Cooler' : 'Warmer'} (${w}%)`;
}
const METALIO_VIBRATION = ['Off', 'Light', 'Medium', 'Strong'];
function showMetalioVibration() {
    document.getElementById('metalio-vibrate-label').textContent =
        METALIO_VIBRATION[Number(document.getElementById('metalio-vibrate').value)] || 'Off';
}
async function getMetalioControls() {
    if (!metalioControlsSupported) return;
    const status = document.getElementById('metalio-settings-status');
    try {
        const response = await fetch('/api/settings/metalio');
        if (!response.ok) throw new Error('load');
        const data = await response.json();
        const set = (id, value) => { document.getElementById(id).value = value; };
        set('metalio-brightness', data.brightness);
        document.getElementById('metalio-brightness-label').textContent = `${data.brightness}%`;
        set('metalio-warmth', data.warmth); showMetalioWarmth();
        set('metalio-volume', data.volume);
        document.getElementById('metalio-volume-label').textContent = data.volume ? `${data.volume}%` : 'Off';
        // Firmware before the touch sound had its own volume: the one volume.
        const touchVolume = Number.isInteger(data.touchVolume) ? data.touchVolume : data.volume;
        set('metalio-touch-volume', touchVolume);
        document.getElementById('metalio-touch-volume-label').textContent = touchVolume ? `${touchVolume}%` : 'Off';
        set('metalio-vibrate', Number.isInteger(data.vibration) ? data.vibration : (data.vibrate ? 2 : 0));
        showMetalioVibration();
        const list = document.getElementById('metalio-keys');
        list.replaceChildren();
        data.keyNames.forEach((name, key) => {
            const label = document.createElement('label');
            label.className = 'text-field';
            const title = document.createElement('span');
            title.textContent = name;
            const select = document.createElement('select');
            select.dataset.key = String(key);
            data.actions.forEach((actionName, action) => {
                const option = document.createElement('option');
                option.value = String(action);
                option.textContent = actionName;
                select.appendChild(option);
            });
            select.value = String(data.keys[key]);
            label.append(title, select);
            list.appendChild(label);
        });
    } catch (_) { status.textContent = 'Could not load light, sound and button settings.'; }
}
async function saveMetalioControls() {
    if (!metalioControlsSupported) return;
    const status = document.getElementById('metalio-settings-status');
    const button = document.getElementById('metalio-settings-save');
    const keys = [...document.querySelectorAll('#metalio-keys select')].map((s) => Number(s.value));
    button.disabled = true; status.textContent = 'Saving…';
    try {
        const response = await fetch('/api/settings/metalio', {
            method: 'POST', headers: {'Content-Type': 'application/json'},
            body: JSON.stringify({
                brightness: Number(document.getElementById('metalio-brightness').value),
                warmth: Number(document.getElementById('metalio-warmth').value),
                volume: Number(document.getElementById('metalio-volume').value),
                touchVolume: Number(document.getElementById('metalio-touch-volume').value),
                vibration: Number(document.getElementById('metalio-vibrate').value),
                keys,
            })
        });
        const data = await response.json();
        if (!response.ok || data.status !== 'ok') throw new Error('save');
        status.textContent = 'Saved. Brightness and warmth apply when the light is on.';
    } catch (_) { status.textContent = 'Could not save. Check the connection and try again.'; }
    finally { button.disabled = false; }
}

async function getLilygoControls() {
    if (!lilygoControlsSupported) return;
    const status = document.getElementById('lilygo-settings-status');
    try {
        const response = await fetch('/api/settings/lilygo');
        if (!response.ok) throw new Error('load');
        const data = await response.json();
        document.getElementById('light-brightness').value = data.brightness;
        document.getElementById('light-brightness-label').textContent = `${data.brightness}%`;
        setRadioValue('front-button', String(data.front));
        setRadioValue('side-button', String(data.side));
    } catch (_) { status.textContent = 'Could not load light and button settings.'; }
}
async function saveLilygoControls() {
    if (!lilygoControlsSupported) return;
    const status = document.getElementById('lilygo-settings-status');
    const button = document.getElementById('lilygo-settings-save');
    button.disabled = true; status.textContent = 'Saving…';
    try {
        const response = await fetch('/api/settings/lilygo', {
            method: 'POST', headers: {'Content-Type':'application/json'},
            body: JSON.stringify({brightness: Number(document.getElementById('light-brightness').value),
                front: Number(getRadioValue('front-button','0')), side: Number(getRadioValue('side-button','0'))})
        });
        const data = await response.json();
        if (!response.ok || data.status !== 'ok') throw new Error('save');
        status.textContent = 'Light and button settings saved. Brightness applies when the light is on.';
    } catch (_) { status.textContent = 'Could not save. Check the connection and try again.'; }
    finally { button.disabled = false; }
}

// === Touch Sounds ===
function getShelfName() {
    fetch('/api/settings/shelf')
        .then(response => response.json())
        .then(data => { document.getElementById('shelf-name').value = data.name || ''; })
        .catch(error => console.error('Error loading the bookshelf name:', error));
}

function saveShelfName() {
    const statusDiv = document.getElementById('shelf-name-status');
    const name = document.getElementById('shelf-name').value.trim();
    statusDiv.textContent = 'Saving…';
    statusDiv.style.color = 'var(--muted)';
    fetch('/api/settings/shelf', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ name }),
    })
        .then(response => response.json())
        .then(data => {
            const ok = data.status === 'ok';
            statusDiv.textContent = ok ? `Saved: ${name ? name + "'s" : 'My'} Bookshelf.` : 'Could not save the name.';
            statusDiv.style.color = ok ? 'var(--accent)' : 'var(--danger)';
        })
        .catch(() => {
            statusDiv.textContent = 'Connection error.';
            statusDiv.style.color = 'var(--danger)';
        });
}

function getApps() {
    fetch('/api/apps')
        .then(response => response.json())
        .then(data => {
            document.getElementById('app-todo').checked = data.todo === true;
            document.getElementById('app-klipper').checked = data.klipper === true;
            document.getElementById('app-inkade').checked = data.inkade === true;
            document.getElementById('app-inkade-choice').classList.toggle('hidden', data.inkadeAvailable !== true);
            document.getElementById('app-music').checked = data.music === true;
            document.getElementById('app-music-choice').classList.toggle('hidden', data.musicAvailable !== true);
        })
        .catch(error => console.error('Error loading apps:', error));
}

function saveApps() {
    const statusDiv = document.getElementById('apps-status');
    statusDiv.textContent = 'Saving…';
    statusDiv.style.color = 'var(--muted)';
    fetch('/api/apps', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
            todo: document.getElementById('app-todo').checked,
            klipper: document.getElementById('app-klipper').checked,
            inkade: document.getElementById('app-inkade').checked,
            music: document.getElementById('app-music').checked,
        }),
    })
        .then(response => response.json())
        .then(data => {
            const ok = data.status === 'ok';
            statusDiv.textContent = ok ? 'Saved. InkDeck is restarting; reload this page in a minute.' : 'Could not save the apps.';
            statusDiv.style.color = ok ? 'var(--accent)' : 'var(--danger)';
        })
        .catch(() => {
            statusDiv.textContent = 'Connection error.';
            statusDiv.style.color = 'var(--danger)';
        });
}

function getSoundSettings() {
    fetch('/api/settings/sound')
        .then(response => response.json())
        .then(data => {
            const card = document.getElementById('sound-settings-card');
            // The Metalio sets its volumes in its own card.
            if (card) card.classList.toggle('hidden', data.supported === false || metalioControlsSupported);
            if (data.enabled !== undefined) {
                setRadioValue('sound-enabled', String(data.enabled));
            }
        })
        .catch(error => console.error('Error loading sound settings:', error));
}

function saveSoundSettings() {
    const enabled = getRadioValue('sound-enabled', 'true') === 'true';
    const statusDiv = document.getElementById('sound-settings-status');
    fetch('/api/settings/sound', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ enabled: enabled }),
    })
        .then(response => response.json())
        .then(data => {
            statusDiv.textContent = data.status === 'ok' ? 'Touch sounds saved.' : 'Error saving touch sounds.';
            statusDiv.style.color = data.status === 'ok' ? 'var(--accent)' : 'var(--danger)';
            if (data.status === 'ok') setTimeout(() => statusDiv.textContent = '', 3000);
        })
        .catch(error => {
            console.error('Error saving sound settings:', error);
            statusDiv.textContent = 'Connection error.';
            statusDiv.style.color = 'var(--danger)';
        });
}

// Switch the app on the device
async function switchDeviceApp(appName) {
    try {
        await fetch('/api/app/switch?name=' + encodeURIComponent(appName));
    } catch (e) {
        console.log("Could not switch device app:", e);
    }
}

async function fetchStatus() {
    try {
        const res = await fetch('/api/status');
        const data = await res.json();
        romUploadsSupported = data.romUpload === true;
        // The top bar names the device this page belongs to.
        if (data.device) {
            document.getElementById('device-name').textContent = data.device;
            document.title = 'InkDeck - ' + data.device;
        }
        if (data.pageBooks === true && !pageBooksSupported) {
            pageBooksSupported = true;
            pageTarget = { width: data.pageWidth || 960, height: data.pageHeight || 1600 };
            document.querySelectorAll('.page-books-only').forEach((el) => el.classList.remove('hidden'));
            document.getElementById('book-file').accept = '.epub,.pdf,.cbz,.zip,.cbr,.rar,.cb7,.7z,.cbt,.ttf';
            document.getElementById('upload-hint').textContent = 'Add EPUB books, PDFs, or manga and comics (CBZ, CBR, CB7 or CBT). PDFs and comics are converted in this browser first.';
        }
        if (data.lilygoControls === true) document.querySelectorAll('.lilygo-gray-only').forEach((el) => el.classList.remove('hidden'));
        const newlySupported = !lilygoControlsSupported && data.lilygoControls === true;
        lilygoControlsSupported = data.lilygoControls === true;
        const newlyMetalio = !metalioControlsSupported && data.metalioControls === true;
        metalioControlsSupported = data.metalioControls === true;
        // The Metalio has its own light and button card instead of the LILYGO's.
        document.getElementById('lilygo-settings-card').classList.toggle('hidden', !lilygoControlsSupported || metalioControlsSupported);
        document.getElementById('metalio-settings-card').classList.toggle('hidden', !metalioControlsSupported);
        if (metalioControlsSupported) document.getElementById('sound-settings-card')?.classList.add('hidden');
        if (newlySupported && !metalioControlsSupported) getLilygoControls();
        if (newlyMetalio) getMetalioControls();
        romMaxBytes = Number(data.romMaxBytes) || 0;
        document.getElementById('games-nav').classList.toggle('hidden', !romUploadsSupported);
        musicSupported = data.music === true;
        document.getElementById('music-nav').classList.toggle('hidden', !musicSupported);
        document.getElementById('music').classList.toggle('hidden', !musicSupported);
        // Tabs for apps that are not installed.
        if (data.apps) {
            document.getElementById('klipper-nav').classList.toggle('hidden', data.apps.klipper !== true);
            document.getElementById('todo-nav').classList.toggle('hidden', data.apps.todo !== true);
        }
        document.getElementById('games').classList.toggle('hidden', !romUploadsSupported);
        document.getElementById('rom-limit').textContent = romUploadsSupported ? `Maximum ROM size: ${formatStorage(romMaxBytes)}. MicroSD required.` : '';
        document.getElementById('battery-val').innerText = data.battery + '%' + (data.charging ? ' (Charging)' : '');
        document.getElementById('uptime-val').innerText = data.uptime;

        // Update version display
        if (data.version) {
            document.getElementById('current-ver').innerText = data.version;
            document.getElementById('version-display').innerText = data.version;
        }

        document.getElementById('freespace-val').innerText =
            formatStorage(data.freeSpace) + ' / ' + formatStorage(data.totalSpace);

        // Update Header
        let voltageText = data.voltage.toFixed(2) + 'V';
        if (data.charging) {
            voltageText += ' ⚡';
            document.getElementById('header-voltage').style.color = '#00ff00'; // Bright Green for charging
        } else {
            document.getElementById('header-voltage').style.color = ''; // Default
        }
        document.getElementById('header-voltage').innerText = voltageText;

        const batIcon = document.getElementById('battery-icon');
        const level = parseInt(data.battery);

        // Snap to grid for CSS classes
        let visualLevel = 0;
        if (level > 90) visualLevel = 100;
        else if (level > 70) visualLevel = 80;
        else if (level > 50) visualLevel = 60;
        else if (level > 30) visualLevel = 40;
        else if (level > 10) visualLevel = 20;
        else visualLevel = 0;

        batIcon.setAttribute('data-level', visualLevel);

        // Update battery icon charging state
        if (data.charging) {
            batIcon.classList.add('charging');
        } else {
            batIcon.classList.remove('charging');
        }

    } catch (e) {
        console.error("Failed to fetch status", e);
    }
}

async function checkUpdate() {
    const btn = document.getElementById('check-update-btn');
    const msg = document.getElementById('update-status');
    const updateBtn = document.getElementById('update-btn');

    btn.innerText = "Checking...";
    msg.innerText = "";
    updateBtn.classList.add('hidden');

    try {
        const res = await fetch('/api/check_update');
        const data = await res.json();

        if (data.hasUpdate) {
            let updateParts = [];
            if (data.hasFirmware) updateParts.push("firmware");
            if (data.hasFilesystem) updateParts.push("web interface");

            msg.innerHTML = `<strong>New version available: ${data.latest}</strong>`;
            if (updateParts.length > 0) {
                msg.innerHTML += `<br><small>Includes: ${updateParts.join(" and ")}</small>`;
            }
            if (data.release_notes) {
                msg.innerHTML += `<br><small>${data.release_notes}</small>`;
            }
            msg.style.color = "var(--accent)";
            updateBtn.classList.remove('hidden');
            btn.innerText = "Check Again";
        } else {
            msg.innerText = "You are up to date.";
            msg.style.color = "var(--muted)";
            btn.innerText = "Check Again";
        }
    } catch (e) {
        msg.innerText = "Error checking update.";
        msg.style.color = "var(--danger)";
        btn.innerText = "Retry";
    }
}

async function performUpdate() {
    if (!confirm("Install update? Device will restart when complete.")) return;

    const msg = document.getElementById('update-status');
    const updateBtn = document.getElementById('update-btn');

    msg.innerText = "Downloading and installing update...";
    msg.style.color = "var(--accent)";
    updateBtn.classList.add('hidden');

    fetch('/api/update/all', { method: 'POST' });
    alert("Update started. The device will reboot when complete. This page will stop responding during the update.");
}

// === Metalio Music app: MP3s and FLACs in /music ===
function updateMusicControls() {
    document.getElementById('music-file').disabled = musicBusy;
    document.getElementById('music-upload-button').disabled = musicBusy;
    document.getElementById('music-refresh-button').disabled = musicBusy;
    document.querySelectorAll('.music-delete').forEach(button => button.disabled = musicBusy);
}

async function fetchMusic() {
    if (!musicSupported) return;
    const list = document.getElementById('music-list');
    list.textContent = 'Loading…';
    try {
        const response = await fetch('/api/music');
        const data = await response.json();
        list.replaceChildren();
        const songs = (data.songs || []).sort((a, b) => a.name.localeCompare(b.name));
        if (!songs.length) list.textContent = 'No songs yet. Upload some MP3 or FLAC files.';
        for (const song of songs) {
            const row = document.createElement('div'); row.className = 'rom-row';
            const name = document.createElement('span'); name.textContent = song.name.replace(/\.(mp3|flac)$/i, '');
            const size = document.createElement('small'); size.textContent = formatFileSize(song.size);
            const actions = document.createElement('div'); actions.className = 'rom-actions';
            const remove = document.createElement('button');
            remove.type = 'button'; remove.className = 'btn danger-outline music-delete';
            remove.textContent = 'Delete'; remove.setAttribute('aria-label', `Delete ${song.name}`);
            remove.disabled = musicBusy;
            remove.onclick = () => deleteMusic(song.name);
            actions.append(size, remove); row.append(name, actions); list.append(row);
        }
    } catch (error) {
        list.textContent = 'Could not load the songs. Check the connection and try again.';
    }
}

async function deleteMusic(name) {
    if (musicBusy || !confirm(`Delete "${name}" from the SD card?`)) return;
    musicBusy = true; updateMusicControls();
    const status = document.getElementById('music-status');
    try {
        const response = await fetch('/api/music/delete?name=' + encodeURIComponent(name), { method: 'DELETE' });
        if (!response.ok) throw new Error(await response.text());
        status.textContent = `Deleted ${name}.`; status.style.color = 'var(--accent)';
    } catch (error) {
        status.textContent = 'Delete failed: ' + (error.message || 'connection lost'); status.style.color = 'var(--danger)';
    } finally {
        musicBusy = false; updateMusicControls();
        fetchMusic();
    }
}

function uploadOneSong(file, onProgress) {
    return new Promise((resolve, reject) => {
        const xhr = new XMLHttpRequest();
        xhr.open('POST', '/api/books/upload?dir=music'); xhr.timeout = 1800000;  // a FLAC album track can be 200 MB
        xhr.upload.onprogress = event => { if (event.lengthComputable) onProgress(event.loaded / event.total); };
        xhr.onload = () => xhr.status === 200 ? resolve() : reject(new Error(xhr.responseText || `Upload failed (${xhr.status})`));
        xhr.onerror = () => reject(new Error('Connection lost'));
        xhr.ontimeout = () => reject(new Error('Upload timed out'));
        const body = new FormData(); body.append('file', file); xhr.send(body);
    });
}

async function uploadMusic() {
    if (!musicSupported || musicBusy) return;
    const input = document.getElementById('music-file');
    const status = document.getElementById('music-status');
    const progress = document.getElementById('music-progress');
    const files = [...input.files].filter(f => /\.(mp3|flac)$/i.test(f.name));
    if (!files.length) { status.textContent = 'Choose one or more .mp3 or .flac files first.'; status.style.color = 'var(--danger)'; return; }
    musicBusy = true; updateMusicControls();
    progress.value = 0; progress.classList.remove('hidden');
    const total = files.reduce((sum, f) => sum + f.size, 0);
    let done = 0, saved = 0;
    const failed = [];
    for (const [i, file] of files.entries()) {
        status.style.color = 'var(--accent)';
        try {
            await uploadOneSong(file, part => {
                progress.value = Math.round((done + part * file.size) * 100 / total);
                status.textContent = `Uploading ${i + 1} of ${files.length}: ${file.name} (${Math.round(part * 100)}%)`;
            });
            saved++;
        } catch (error) {
            failed.push(`${file.name}: ${error.message}`);
        }
        done += file.size;
    }
    progress.value = 100;
    musicBusy = false; updateMusicControls();
    if (failed.length) {
        status.textContent = `Saved ${saved} of ${files.length}. Failed: ${failed.join('; ')}`;
        status.style.color = 'var(--danger)';
    } else {
        status.textContent = `Saved ${saved} song${saved === 1 ? '' : 's'} to /music. Reopen Music on the device to see them.`;
        status.style.color = 'var(--accent)';
        input.value = '';
    }
    fetchMusic();
}

// === LILYGO-only Game ROM Management ===
async function fetchRoms() {
    if (!romUploadsSupported || romUploading || romDeleting) return;
    const requestId = ++romListRequest;
    const list = document.getElementById('rom-list');
    list.textContent = 'Loading…';
    try {
        const response = await fetch('/api/roms');
        const data = await response.json();
        if (requestId !== romListRequest || romUploading || romDeleting) return;
        if (!response.ok) throw new Error(data.error || 'Unable to load ROMs.');
        list.replaceChildren();
        if (!data.roms.length) list.textContent = 'No ROMs yet. Upload a Game Boy or NES ROM, or an Arduboy .hex game.';
        for (const rom of data.roms) {
            const row = document.createElement('div'); row.className = 'rom-row';
            const name = document.createElement('span'); name.textContent = rom.name;
            const size = document.createElement('small'); size.textContent = formatFileSize(rom.size);
            if (typeof rom.size === 'number' && Number.isSafeInteger(rom.size) && rom.size >= 0)
                size.title = `${rom.size.toLocaleString()} bytes`;
            const actions = document.createElement('div'); actions.className = 'rom-actions';
            const remove = document.createElement('button');
            remove.type = 'button'; remove.className = 'btn danger-outline rom-delete';
            remove.textContent = 'Delete'; remove.setAttribute('aria-label', `Delete ${rom.name}`);
            remove.disabled = romUploading || romDeleting;
            remove.onclick = () => deleteRom(rom.name);
            actions.append(size, remove); row.append(name, actions); list.append(row);
        }
    } catch (error) {
        if (requestId === romListRequest && !romUploading && !romDeleting)
            list.textContent = error.message || 'Connection lost. Return the device to its home screen.';
    }
}

async function deleteRom(name) {
    if (!romUploadsSupported || romUploading || romDeleting) return;
    if (!confirm(`Delete "${name}" from the SD card?\n\nOnly the ROM will be removed. Saved games will be kept. You will need to upload the ROM again to play it.`)) return;
    romDeleting = true; ++romListRequest; updateRomControls();
    const status = document.getElementById('rom-status');
    status.textContent = 'Deleting ROM…'; status.style.color = 'var(--muted)';
    const controller = new AbortController();
    const timeout = setTimeout(() => controller.abort(), 15000);
    try {
        const response = await fetch('/api/roms/delete?name=' + encodeURIComponent(name), {
            method: 'DELETE', signal: controller.signal
        });
        const data = await response.json();
        if (!response.ok) throw new Error(data.error || `Delete failed (${response.status}).`);
        status.textContent = `Deleted ${name}. Saved games were kept.`;
        status.style.color = 'var(--accent)';
    } catch (error) {
        status.textContent = error.name === 'AbortError' ?
            'Delete timed out. Check the ROM list before retrying.' :
            (error.message || 'Delete failed. Return InkDeck to its home screen and retry.');
        status.style.color = 'var(--danger)';
    } finally {
        clearTimeout(timeout);
        romDeleting = false; updateRomControls();
        await fetchRoms();
    }
}

function uploadRom() {
    if (!romUploadsSupported || romUploading || romDeleting) return;
    const input = document.getElementById('rom-file');
    const file = input.files[0];
    const status = document.getElementById('rom-status');
    const progress = document.getElementById('rom-progress');
    if (!file || !/\.(gb|gbc|nes|hex)$/i.test(file.name)) { status.textContent = 'Choose a .gb/.gbc or .nes ROM, or an Arduboy .hex game, first.'; return; }
    const isGb = /\.(gb|gbc)$/i.test(file.name);
    const minimum = isGb ? 32768 : 16400;
    const maximum = Math.min(romMaxBytes, isGb ? 8 * 1024 * 1024 : 2 * 1024 * 1024);
    if (file.size < minimum || file.size > maximum) { status.textContent = `This ROM must be between ${formatFileSize(minimum)} and ${formatStorage(maximum)}.`; return; }
    romUploading = true; ++romListRequest; updateRomControls();
    progress.value = 0; progress.classList.remove('hidden');
    status.textContent = 'Uploading to /roms…'; status.style.color = 'var(--accent)';
    const xhr = new XMLHttpRequest();
    xhr.open('POST', '/api/roms/upload'); xhr.timeout = 300000;
    xhr.upload.onprogress = event => {
        if (!event.lengthComputable) return;
        const percent = Math.round(event.loaded * 100 / event.total);
        progress.value = percent;
        status.textContent = percent < 100 ? `Uploading… ${percent}%` : 'Verifying ROM and saving to SD…';
    };
    function finish(message, success) {
        romUploading = false; updateRomControls();
        status.textContent = message; status.style.color = success ? 'var(--accent)' : 'var(--danger)';
        if (success) { progress.value = 100; input.value = ''; fetchRoms(); }
    }
    xhr.onload = () => {
        let data;
        try { data = JSON.parse(xhr.responseText); } catch (_) { finish('Unexpected response; check the ROM list before retrying.', false); return; }
        if (xhr.status === 201) finish(`Saved to ${data.path}. Open Inkade on your device to play.`, true);
        else finish(data.error || `Upload failed (${xhr.status}).`, false);
    };
    xhr.onerror = () => finish('Connection lost. Return InkDeck to its home screen and check the ROM list before retrying.', false);
    xhr.ontimeout = () => finish('Upload timed out. Check Wi-Fi and the ROM list before retrying.', false);
    xhr.onabort = () => finish('Upload cancelled.', false);
    const body = new FormData(); body.append('file', file); xhr.send(body);
}

// === Ereader Book Management ===
let libraryBooks = [];
let chapterRequest = 0;  // the newest chapter panel; older polls give up

// The device reads the chapter list from the book on its main loop, so the
// first request queues it (202) and the page polls until it is ready.
async function openChapters(index) {
    const book = libraryBooks[index];
    if (!book) return;
    const request = ++chapterRequest;
    const panel = document.getElementById('chapter-panel');
    const list = document.getElementById('chapter-list');
    const status = document.getElementById('chapter-status');
    document.getElementById('chapter-book').textContent = book.name;
    list.replaceChildren();
    status.textContent = 'Reading the chapters from the book…';
    status.style.color = '';
    panel.hidden = false;
    panel.scrollIntoView({ behavior: 'smooth', block: 'nearest' });

    const file = encodeURIComponent(book.filename);
    const deadline = Date.now() + 60000;
    let first = true;
    while (Date.now() < deadline) {
        let res;
        try {
            res = await fetch(`/api/chapters?file=${file}${first ? '&start=1' : ''}`);
        } catch (e) {
            if (request !== chapterRequest) return;
            status.textContent = 'Lost the connection to InkDeck. Return it to the library and try again.';
            status.style.color = 'var(--danger)';
            return;
        }
        first = false;
        if (request !== chapterRequest) return;
        if (res.status === 202) {
            await new Promise(resolve => setTimeout(resolve, 700));
            if (request !== chapterRequest) return;
            continue;
        }
        const data = await res.json().catch(() => ({}));
        if (!res.ok || data.status !== 'ok') {
            status.textContent = data.message || 'Could not read the chapters.';
            status.style.color = 'var(--danger)';
            return;
        }
        showChapterList(book, data);
        return;
    }
    if (request === chapterRequest) {
        status.textContent = 'InkDeck took too long to read this book. Try again.';
        status.style.color = 'var(--danger)';
    }
}

// Some books title their chapters "1", "2", ...: show those as "Chapter 1".
function chapterLabel(chapter) {
    return /^\d+$/.test(chapter.title) ? `Chapter ${chapter.title}` : chapter.title;
}

function showChapterList(book, data) {
    const list = document.getElementById('chapter-list');
    const status = document.getElementById('chapter-status');
    if (data.title) document.getElementById('chapter-book').textContent = data.title;
    if (!data.chapters || data.chapters.length === 0) {
        status.textContent = 'This book has no chapters to choose from.';
        return;
    }
    // The chapter being read: the last listed one at or before the saved section.
    let currentIndex = -1;
    data.chapters.forEach((chapter, i) => { if (data.current >= 0 && chapter.index <= data.current) currentIndex = i; });
    status.textContent = currentIndex >= 0 ? 'Pick a chapter to start from. The marked one is where you are now.'
                                           : 'Pick a chapter to start from.';
    status.style.color = '';
    list.replaceChildren(...data.chapters.map((chapter, i) => {
        const button = document.createElement('button');
        button.type = 'button';
        button.className = 'chapter-item' + (i === currentIndex ? ' current' : '');
        button.textContent = chapterLabel(chapter);
        button.onclick = () => startAtChapter(book, chapter, button);
        return button;
    }));
}

async function startAtChapter(book, chapter, button) {
    const status = document.getElementById('chapter-status');
    status.textContent = 'Saving…';
    status.style.color = '';
    try {
        const res = await fetch(`/api/chapter/start?file=${encodeURIComponent(book.filename)}&chapter=${chapter.index}`,
                                { method: 'POST' });
        const data = await res.json().catch(() => ({}));
        if (!res.ok || data.status !== 'ok') throw new Error(data.message || 'Could not save the chapter.');
        document.querySelectorAll('#chapter-list .chapter-item.current').forEach(item => item.classList.remove('current'));
        button.classList.add('current');
        status.textContent = `Done. Open "${book.name}" on your InkDeck and it starts at "${chapterLabel(chapter)}".`;
        status.style.color = 'var(--accent)';
        getReaderProgress();
    } catch (e) {
        status.textContent = e.message;
        status.style.color = 'var(--danger)';
    }
}

function closeChapters() {
    chapterRequest++;
    document.getElementById('chapter-panel').hidden = true;
}

async function fetchBooks() {
    const bookList = document.getElementById('book-list');
    bookList.innerHTML = '<p>Loading...</p>';

    try {
        const res = await fetch('/api/books');
        const data = await res.json();

        libraryBooks = data.books || [];
        if (data.books && data.books.length > 0) {
            bookList.innerHTML = data.books.map((book, index) => {
                const isFont = book.filename.endsWith('.ttf');
                const isPages = book.filename.endsWith('.cbz');
                const isEpub = book.filename.toLowerCase().endsWith('.epub');
                return `
                <div class="book-item">
                    <span class="book-title">${isFont ? '📂 [Font] ' : isPages ? '🖼️ ' : '📖 '}${book.name}</span>
                    <span class="book-size">${Math.round(book.size / 1024)} KB</span>
                    ${isEpub ? `<button class="btn-edit" onclick="openChapters(${index})">Chapters</button>` : ''}
                    <button class="btn-delete" onclick="deleteBook('${book.filename}', '${book.name}')">Delete</button>
                </div>
            `}).join('');
        } else {
            bookList.innerHTML = '<p class="hint">No books uploaded yet.</p>';
        }
    } catch (e) {
        bookList.innerHTML = '<p class="error">Error loading books.</p>';
        console.error("Failed to fetch books", e);
    }
}

function uploadBook() {
    const fileInput = document.getElementById('book-file');
    const status = document.getElementById('upload-status');
    const progressContainer = document.getElementById('upload-progress');
    const progressBar = document.getElementById('upload-progress-bar');

    if (!fileInput.files.length) {
        status.innerText = "Please select a file.";
        status.style.color = "var(--danger)";
        return;
    }

    const file = fileInput.files[0];
    const lowerName = file.name.toLowerCase();
    if (pageBooksSupported && PageBooks.isPageBook(lowerName)) {
        convertAndUploadPageBook(file);
        return;
    }
    if (!lowerName.endsWith('.epub') && !lowerName.endsWith('.ttf')) {
        status.innerText = pageBooksSupported ? "Choose an EPUB, PDF, CBZ, CBR, CB7, CBT or ZIP file." : "Only .epub and .ttf files are supported.";
        status.style.color = "var(--danger)";
        return;
    }
    sendBook(file);
}

// PDFs and comic archives become a CBZ of device-sized gray pages first.
async function convertAndUploadPageBook(file) {
    const status = document.getElementById('upload-status');
    const progressContainer = document.getElementById('upload-progress');
    const progressBar = document.getElementById('upload-progress-bar');
    const button = document.querySelector('[onclick="uploadBook()"]');
    progressContainer.classList.remove('hidden');
    progressBar.style.width = '0%';
    status.style.color = "var(--accent)";
    status.innerText = "Preparing pages...";
    if (button) button.disabled = true;
    try {
        const converted = await PageBooks.convert(file, pageTarget, (done, total) => {
            progressBar.style.width = (total ? done * 100 / total : 0) + '%';
            status.innerText = total ? `Preparing pages... ${done} of ${total}` : `Unpacking... ${done} pages`;
        });
        sendBook(converted, `${converted.name} (${Math.round(converted.size / 1048576)} MB)`);
    } catch (e) {
        progressContainer.classList.add('hidden');
        status.innerText = "Could not convert: " + e.message;
        status.style.color = "var(--danger)";
        console.error(e);
    } finally {
        if (button) button.disabled = false;
    }
}

function sendBook(file, label = '') {
    const fileInput = document.getElementById('book-file');
    const status = document.getElementById('upload-status');
    const progressContainer = document.getElementById('upload-progress');
    const progressBar = document.getElementById('upload-progress-bar');

    // Show progress bar and reset
    progressContainer.classList.remove('hidden');
    progressBar.style.width = '0%';
    status.innerText = "Uploading...";
    status.style.color = "var(--accent)";

    const formData = new FormData();
    formData.append('file', file);

    // Use XMLHttpRequest for progress tracking
    const xhr = new XMLHttpRequest();

    // Track upload progress
    xhr.upload.addEventListener('progress', (e) => {
        if (e.lengthComputable) {
            const percentComplete = (e.loaded / e.total) * 100;
            progressBar.style.width = percentComplete + '%';
            status.innerText = `Uploading${label ? ' ' + label : ''}... ${Math.round(percentComplete)}%`;
        }
    });

    // Handle completion
    xhr.addEventListener('load', () => {
        if (xhr.status === 200) {
            progressBar.style.width = '100%';
            status.innerText = "Upload complete!";
            status.style.color = "var(--accent)";
            fileInput.value = '';

            // Hide progress bar after a delay
            setTimeout(() => {
                progressContainer.classList.add('hidden');
            }, 2000);

            fetchBooks();
        } else {
            progressContainer.classList.add('hidden');
            status.innerText = "Upload failed: " + xhr.responseText;
            status.style.color = "var(--danger)";
        }
    });

    // Handle errors
    xhr.addEventListener('error', () => {
        progressContainer.classList.add('hidden');
        status.innerText = "Upload error.";
        status.style.color = "var(--danger)";
        console.error("Upload failed");
    });

    // Send the request
    xhr.open('POST', '/api/books/upload');
    xhr.send(formData);
}

async function deleteBook(filename, displayName) {
    // Use display name for confirmation, filename for API call
    const nameToShow = displayName || filename;
    if (!confirm(`Delete "${nameToShow}"?`)) return;

    try {
        const res = await fetch('/api/books/delete?name=' + encodeURIComponent(filename), {
            method: 'DELETE'
        });

        if (res.ok) {
            fetchBooks();
        } else {
            alert("Failed to delete book.");
        }
    } catch (e) {
        alert("Error deleting book.");
        console.error("Delete failed", e);
    }
}

// Initial Load
setInterval(fetchStatus, 5000);
fetchStatus();
getReaderSettings();
getReaderProgress();
getKlipperSettings();
getSleepSettings();
getGamepad();
getDisplaySettings();
getWifiStatus();

// === Wi-Fi ===
let wifiPoll = null;

function getWifiStatus(waitingFor, tries = 0) {
    fetch('/api/wifi/status')
        .then(response => response.json())
        .then(data => {
            const status = document.getElementById('wifi-status');
            if (data.sta_connected) {
                status.textContent = `Connected to ${data.sta_ssid} at ${data.sta_ip}.` +
                    (data.ap_active ? ` Join ${data.sta_ssid} again and open http://${data.sta_ip}` : '');
            } else if (waitingFor && tries >= 15) {
                status.textContent = `Could not join ${waitingFor}. Check the password and try again.`;
            } else if (waitingFor) {
                status.textContent = `Connecting to ${waitingFor}...`;
                clearTimeout(wifiPoll);
                wifiPoll = setTimeout(() => getWifiStatus(waitingFor, tries + 1), 2000);
            } else {
                status.textContent = data.ap_active ? `Not connected. InkDeck is running its own hotspot, ${data.ap_ssid}.` : 'Not connected.';
            }
        })
        .catch(() => {
            // Joining a network on another channel can briefly drop the hotspot.
            if (waitingFor && tries < 15) { clearTimeout(wifiPoll); wifiPoll = setTimeout(() => getWifiStatus(waitingFor, tries + 1), 3000); }
        });
}

function scanWifi() {
    document.getElementById('wifi-status').textContent = 'Scanning...';
    fetch('/api/wifi/scan')
        .then(response => response.json().then(data => ({ code: response.status, data })))
        .then(({ code, data }) => {
            if (code === 202) { clearTimeout(wifiPoll); wifiPoll = setTimeout(scanWifi, 1500); return; }
            const list = document.getElementById('wifi-found');
            list.innerHTML = '';
            const seen = new Set();
            (data.networks || []).filter(n => n.ssid && !seen.has(n.ssid) && seen.add(n.ssid)).sort((a, b) => b.rssi - a.rssi).forEach(n => {
                const item = document.createElement('li');
                const label = document.createElement('span');
                label.textContent = n.ssid + (n.secure ? '' : ' (open)');
                const button = document.createElement('button');
                button.className = 'btn';
                button.textContent = 'Choose';
                button.onclick = () => {
                    document.getElementById('wifi-ssid').value = n.ssid;
                    document.getElementById('wifi-password').focus();
                };
                item.append(label, button);
                list.append(item);
            });
            document.getElementById('wifi-status').textContent = seen.size ? 'Choose your network.' : 'No networks found. Scan again.';
        })
        .catch(() => { document.getElementById('wifi-status').textContent = 'Connection error.'; });
}

function connectWifi() {
    const ssid = document.getElementById('wifi-ssid').value.trim();
    const password = document.getElementById('wifi-password').value;
    const status = document.getElementById('wifi-status');
    if (!ssid) { status.textContent = 'Choose or type a network name.'; return; }
    if (password && (password.length < 8 || password.length > 63)) { status.textContent = 'Wi-Fi passwords are 8 to 63 characters.'; return; }
    status.textContent = `Connecting to ${ssid}...`;
    fetch('/api/wifi/connect', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ ssid, password }),
    })
        .then(() => { clearTimeout(wifiPoll); wifiPoll = setTimeout(() => getWifiStatus(ssid), 3000); })
        .catch(() => { status.textContent = 'Connection error.'; });
}

function setRadioValue(name, value) {
    const option = document.querySelector(`input[name="${name}"][value="${value}"]`);
    if (option) option.checked = true;
}

function formatStorage(bytes) {
    const value = Number(bytes) || 0;
    const gibibyte = 1024 * 1024 * 1024;
    const mebibyte = 1024 * 1024;
    if (value >= gibibyte) {
        const amount = value / gibibyte;
        return amount.toFixed(amount >= 10 ? 1 : 2) + ' GB';
    }
    return Math.round(value / mebibyte) + ' MB';
}

// ROMs can be far smaller than 1 MB; never round a nonempty ROM down to zero.
// Keep the dashboard's MB/GB formatter separate from individual file sizes.
function formatFileSize(bytes) {
    if (typeof bytes !== 'number' || !Number.isSafeInteger(bytes) || bytes < 0) return 'Unknown size';
    if (bytes < 1024) return `${bytes} B`;
    const units = ['KB', 'MB', 'GB', 'TB', 'PB'];
    let amount = bytes / 1024, unit = 0;
    while (amount >= 1024 && unit < units.length - 1) { amount /= 1024; unit++; }
    return amount.toLocaleString(undefined, { maximumFractionDigits: 2 }) + ' ' + units[unit];
}

function getRadioValue(name, fallback) {
    const selected = document.querySelector(`input[name="${name}"]:checked`);
    return selected ? selected.value : fallback;
}

// The reading-size slider and its number box show the same value.
document.addEventListener('DOMContentLoaded', () => {
    const sizeInput = document.getElementById('font-px');
    const sizeRange = document.getElementById('font-px-range');
    if (!sizeInput || !sizeRange) return;
    sizeRange.addEventListener('input', () => { sizeInput.value = sizeRange.value; });
    sizeInput.addEventListener('input', () => { sizeRange.value = sizeInput.value; });
});

function getReaderSettings() {
    fetch('/api/settings/reader')
        .then(response => response.json())
        .then(data => {
            if (data.refreshFrequency) {
                document.getElementById('refresh-rate').value = data.refreshFrequency;
            }
            const sizeInput = document.getElementById('font-px');
            const sizeRange = document.getElementById('font-px-range');
            for (const input of [sizeInput, sizeRange]) {
                if (data.fontPxMin) input.min = data.fontPxMin;
                if (data.fontPxMax) input.max = data.fontPxMax;
                if (data.fontPx) input.value = data.fontPx;
            }
            setRadioValue('font-family', data.fontFamily || 'openSans');
            document.getElementById('show-chapter').checked = data.showChapter !== false;
            document.getElementById('show-page-number').checked = data.showPageNumber !== false;
            document.getElementById('show-reading-percentage').checked = data.showReadingPercentage !== false;
            document.getElementById('manga-rtl').checked = data.mangaRightToLeft === true;
            document.getElementById('gray-pages').checked = data.grayPages !== false;
            setRadioValue('zoom-style', data.grayZoom === true ? 'gray' : 'fast');
            const turnStyles = data.pageTurnStyles || 0;
            document.querySelectorAll('.page-turn-only').forEach((el) => el.classList.toggle('hidden', turnStyles < 3));
            document.querySelectorAll('.page-flip-only').forEach((el) => el.classList.toggle('hidden', turnStyles < 4));
            setRadioValue('page-turn', data.pageTurn || 'standard');
        })
        .catch(error => console.error('Error loading reader settings:', error));
}

function saveReaderSettings() {
    const refreshRate = parseInt(document.getElementById('refresh-rate').value);
    const sizeInput = document.getElementById('font-px');
    const fontPx = Math.min(parseInt(sizeInput.max), Math.max(parseInt(sizeInput.min), parseInt(sizeInput.value) || 24));
    sizeInput.value = fontPx;
    document.getElementById('font-px-range').value = fontPx;
    const fontFamily = getRadioValue('font-family', 'openSans');
    const showChapter = document.getElementById('show-chapter').checked;
    const showPageNumber = document.getElementById('show-page-number').checked;
    const showReadingPercentage = document.getElementById('show-reading-percentage').checked;
    const statusDiv = document.getElementById('reader-settings-status');

    fetch('/api/settings/reader', {
        method: 'POST',
        headers: {
            'Content-Type': 'application/json',
        },
        body: JSON.stringify({
            refreshFrequency: refreshRate,
            fontPx: fontPx,
            fontFamily: fontFamily,
            showChapter: showChapter,
            showPageNumber: showPageNumber,
            showReadingPercentage: showReadingPercentage,
            mangaRightToLeft: document.getElementById('manga-rtl').checked,
            grayPages: document.getElementById('gray-pages').checked,
            grayZoom: getRadioValue('zoom-style', 'fast') === 'gray',
            pageTurn: getRadioValue('page-turn', 'standard')
        }),
    })
        .then(response => response.json())
        .then(data => {
            if (data.status === 'ok') {
                statusDiv.textContent = "Settings saved!";
                statusDiv.style.color = "var(--accent)";
                setTimeout(() => statusDiv.textContent = "", 3000);
            } else {
                statusDiv.textContent = "Error saving settings.";
                statusDiv.style.color = "var(--danger)";
            }
        })
        .catch(error => {
            console.error('Error saving settings:', error);
            statusDiv.textContent = "Connection error.";
            statusDiv.style.color = "var(--danger)";
        });
}

function getReaderProgress() {
    fetch('/api/reader/progress')
        .then(response => response.json())
        .then(data => {
            const status = document.getElementById('reader-progress-status');
            if (!status) return;

            if (data.exists) {
                const name = data.displayName || data.lastBook || 'Saved book';
                const page = data.page || 1;
                status.textContent = `${name} - page ${page}${data.resumeOnBoot ? ' (will resume on boot)' : ''}`;
            } else {
                status.textContent = 'No saved reading position.';
            }
        })
        .catch(error => console.error('Error loading reader progress:', error));
}

function resetReaderProgress() {
    if (!confirm('Reset saved reading progress? This will not delete any books.')) return;

    const statusDiv = document.getElementById('reader-progress-reset-status');
    fetch('/api/reader/progress', { method: 'DELETE' })
        .then(response => response.json())
        .then(data => {
            if (data.status === 'ok') {
                statusDiv.textContent = 'Reading progress reset.';
                statusDiv.style.color = 'var(--accent)';
                getReaderProgress();
                setTimeout(() => statusDiv.textContent = '', 3000);
            } else {
                statusDiv.textContent = 'Error resetting progress.';
                statusDiv.style.color = 'var(--danger)';
            }
        })
        .catch(error => {
            console.error('Error resetting reader progress:', error);
            statusDiv.textContent = 'Connection error.';
            statusDiv.style.color = 'var(--danger)';
        });
}

// === Klipper Settings ===
function getKlipperSettings() {
    fetch('/api/settings/klipper')
        .then(response => response.json())
        .then(data => {
            if (data.fullRefreshInterval !== undefined) {
                document.getElementById('klipper-refresh').value = data.fullRefreshInterval;
            }
            if (data.statusUpdateInterval !== undefined) {
                document.getElementById('klipper-update-interval').value = data.statusUpdateInterval;
            }
        })
        .catch(error => console.error('Error loading Klipper settings:', error));
}

function saveKlipperSettings() {
    const refreshInterval = parseInt(document.getElementById('klipper-refresh').value);
    const updateInterval = parseInt(document.getElementById('klipper-update-interval').value);
    const statusDiv = document.getElementById('klipper-settings-status');

    fetch('/api/settings/klipper', {
        method: 'POST',
        headers: {
            'Content-Type': 'application/json',
        },
        body: JSON.stringify({ fullRefreshInterval: refreshInterval, statusUpdateInterval: updateInterval }),
    })
        .then(response => response.json())
        .then(data => {
            if (data.status === 'ok') {
                statusDiv.textContent = "Settings saved!";
                statusDiv.style.color = "var(--accent)";
                setTimeout(() => statusDiv.textContent = "", 3000);
            } else {
                statusDiv.textContent = "Error saving settings.";
                statusDiv.style.color = "var(--danger)";
            }
        })
        .catch(error => {
            console.error('Error saving Klipper settings:', error);
            statusDiv.textContent = "Connection error.";
            statusDiv.style.color = "var(--danger)";
        });
}

// === Bluetooth gamepad ===
let gamepadPoll = null;
function getGamepad() {
    fetch('/api/gamepad')
        .then(response => response.json())
        .then(renderGamepad)
        .catch(error => console.error('Error loading gamepad status:', error));
}

function renderGamepad(data) {
    const status = document.getElementById('gamepad-status');
    if (!status) return;
    const states = {off: 'Bluetooth off', idle: 'Not connected', scanning: 'Scanning...', connecting: 'Connecting...', connected: 'Connected'};
    let text = states[data.state] || data.state;
    if (data.address) {
        text = (data.name || data.address) + ' - ' + text;
        if (data.state === 'connected' && data.battery) text += ' (battery ' + data.battery + '%)';
    } else if (data.state !== 'scanning') {
        text = 'No gamepad paired.';
    }
    status.textContent = text;
    document.getElementById('gamepad-forget').hidden = !data.address;
    const list = document.getElementById('gamepad-found');
    list.innerHTML = '';
    (data.found || []).filter(f => f.gamepad || f.name).sort((a, b) => (b.gamepad - a.gamepad) || (b.rssi - a.rssi)).forEach(f => {
        const item = document.createElement('li');
        const label = document.createElement('span');
        label.textContent = (f.name || 'Unnamed device') + (f.gamepad ? '' : ' (not a HID device)') + '  ' + f.address;
        const button = document.createElement('button');
        button.className = 'btn';
        button.textContent = f.address === data.address ? 'Paired' : 'Pair';
        button.disabled = f.address === data.address;
        button.onclick = () => pairGamepad(f);
        item.append(label, button);
        list.append(item);
    });
    if (data.state === 'scanning' || data.state === 'connecting') {
        clearTimeout(gamepadPoll);
        gamepadPoll = setTimeout(getGamepad, 1500);
    }
}

function scanGamepads() {
    document.getElementById('gamepad-status').textContent = 'Scanning...';
    fetch('/api/gamepad/scan', {method: 'POST'})
        .then(() => { clearTimeout(gamepadPoll); gamepadPoll = setTimeout(getGamepad, 1500); })
        .catch(() => { document.getElementById('gamepad-status').textContent = 'Connection error.'; });
}

function pairGamepad(device) {
    document.getElementById('gamepad-status').textContent = 'Pairing with ' + (device.name || device.address) + '...';
    fetch('/api/gamepad/pair', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify({address: device.address, type: device.type, name: device.name})
    }).then(() => { clearTimeout(gamepadPoll); gamepadPoll = setTimeout(getGamepad, 2000); })
      .catch(() => { document.getElementById('gamepad-status').textContent = 'Connection error.'; });
}

function forgetGamepad() {
    if (!confirm('Forget this gamepad? You can pair it again later.')) return;
    fetch('/api/gamepad/forget', {method: 'POST'}).then(() => setTimeout(getGamepad, 500));
}

// === Sleep Settings ===
function getSleepSettings() {
    fetch('/api/settings/sleep')
        .then(response => response.json())
        .then(data => {
            if (data.sleepTimeout !== undefined) {
                document.getElementById('sleep-timeout').value = data.sleepTimeout;
            }
            if (data.sleepMessage !== undefined) {
                document.getElementById('sleep-message').value = data.sleepMessage;
            }
            document.getElementById('sleep-screen').value = ['message', 'coverOnly'].includes(data.sleepScreen) ? data.sleepScreen : 'cover';
        })
        .catch(error => console.error('Error loading sleep settings:', error));
}

function saveSleepSettings() {
    const sleepTimeout = parseInt(document.getElementById('sleep-timeout').value);
    const sleepMessage = document.getElementById('sleep-message').value;
    const sleepScreen = document.getElementById('sleep-screen').value;
    const statusDiv = document.getElementById('sleep-settings-status');

    fetch('/api/settings/sleep', {
        method: 'POST',
        headers: {
            'Content-Type': 'application/json',
        },
        body: JSON.stringify({ sleepTimeout: sleepTimeout, sleepMessage: sleepMessage, sleepScreen: sleepScreen }),
    })
        .then(response => response.json())
        .then(data => {
            if (data.status === 'ok') {
                statusDiv.textContent = "Settings saved!";
                statusDiv.style.color = "var(--accent)";
                setTimeout(() => statusDiv.textContent = "", 3000);
            } else {
                statusDiv.textContent = "Error saving settings.";
                statusDiv.style.color = "var(--danger)";
            }
        })
        .catch(error => {
            console.error('Error saving sleep settings:', error);
            statusDiv.textContent = "Connection error.";
            statusDiv.style.color = "var(--danger)";
        });
}

// === Display Orientation ===
function getDisplaySettings() {
    fetch('/api/settings/display')
        .then(response => response.json())
        .then(data => {
            if (data.rotation !== undefined) {
                setRadioValue('display-rotation', String(data.rotation));
            }
        })
        .catch(error => console.error('Error loading display settings:', error));
}

function saveDisplaySettings() {
    const rotation = parseInt(getRadioValue('display-rotation', '3'));
    const statusDiv = document.getElementById('display-settings-status');

    fetch('/api/settings/display', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ rotation: rotation }),
    })
        .then(response => response.json())
        .then(data => {
            if (data.status === 'ok') {
                statusDiv.textContent = "Orientation applied.";
                statusDiv.style.color = "var(--accent)";
                setTimeout(() => statusDiv.textContent = "", 3000);
            } else {
                statusDiv.textContent = "Error applying orientation.";
                statusDiv.style.color = "var(--danger)";
            }
        })
        .catch(error => {
            console.error('Error saving display settings:', error);
            statusDiv.textContent = "Connection error.";
            statusDiv.style.color = "var(--danger)";
        });
}

// === Todo Management ===
async function fetchTodos() {
    const todoList = document.getElementById('todo-list');
    todoList.innerHTML = '<p>Loading...</p>';

    try {
        const res = await fetch('/api/todos');
        const data = await res.json();

        if (data.todos && data.todos.length > 0) {
            todoList.innerHTML = data.todos.map(todo => `
                <div class="todo-item ${todo.completed ? 'completed' : ''}" data-id="${todo.id}">
                    <input type="checkbox" class="todo-checkbox" ${todo.completed ? 'checked' : ''} onchange="toggleTodo(${todo.id})">
                    <span class="todo-text" ondblclick="startEditTodo(${todo.id}, this)">${escapeHtml(todo.text)}</span>
                    <div class="todo-actions">
                        <button class="btn-edit" onclick="startEditTodo(${todo.id}, this.parentElement.previousElementSibling)">Edit</button>
                        <button class="btn-delete" onclick="deleteTodo(${todo.id})">Delete</button>
                    </div>
                </div>
            `).join('');
        } else {
            todoList.innerHTML = '<p class="hint">No tasks yet. Add one above!</p>';
        }
    } catch (e) {
        todoList.innerHTML = '<p class="error">Error loading tasks.</p>';
        console.error("Failed to fetch todos", e);
    }
}

function escapeHtml(text) {
    const div = document.createElement('div');
    div.textContent = text;
    return div.innerHTML;
}

async function addTodo() {
    const input = document.getElementById('new-todo-input');
    const text = input.value.trim();

    if (!text) {
        input.focus();
        return;
    }

    try {
        const res = await fetch('/api/todos/add', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ text: text })
        });

        if (res.ok) {
            input.value = '';
            fetchTodos();
        } else {
            alert("Failed to add task.");
        }
    } catch (e) {
        alert("Error adding task.");
        console.error("Add todo failed", e);
    }
}

async function toggleTodo(id) {
    try {
        const res = await fetch('/api/todos/toggle', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ id: id })
        });

        if (res.ok) {
            fetchTodos();
        } else {
            alert("Failed to toggle task.");
        }
    } catch (e) {
        alert("Error toggling task.");
        console.error("Toggle todo failed", e);
    }
}

function startEditTodo(id, spanElement) {
    const currentText = spanElement.textContent;
    const input = document.createElement('input');
    input.type = 'text';
    input.value = currentText;
    input.className = 'todo-edit-input';

    const saveEdit = async () => {
        const newText = input.value.trim();
        if (newText && newText !== currentText) {
            await editTodo(id, newText);
        } else {
            fetchTodos(); // Restore original if cancelled
        }
    };

    input.onblur = saveEdit;
    input.onkeydown = (e) => {
        if (e.key === 'Enter') {
            input.blur();
        } else if (e.key === 'Escape') {
            input.value = currentText;
            input.blur();
        }
    };

    spanElement.replaceWith(input);
    input.focus();
    input.select();
}

async function editTodo(id, text) {
    try {
        const res = await fetch('/api/todos/edit', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ id: id, text: text })
        });

        if (res.ok) {
            fetchTodos();
        } else {
            alert("Failed to edit task.");
            fetchTodos();
        }
    } catch (e) {
        alert("Error editing task.");
        console.error("Edit todo failed", e);
        fetchTodos();
    }
}

async function deleteTodo(id) {
    if (!confirm("Delete this task?")) return;

    try {
        const res = await fetch('/api/todos/delete?id=' + encodeURIComponent(id), {
            method: 'DELETE'
        });

        if (res.ok) {
            fetchTodos();
        } else {
            alert("Failed to delete task.");
        }
    } catch (e) {
        alert("Error deleting task.");
        console.error("Delete todo failed", e);
    }
}

// Handle Enter key in todo input
document.addEventListener('DOMContentLoaded', () => {
    const todoInput = document.getElementById('new-todo-input');
    if (todoInput) {
        todoInput.addEventListener('keydown', (e) => {
            if (e.key === 'Enter') {
                addTodo();
            }
        });
    }
});
