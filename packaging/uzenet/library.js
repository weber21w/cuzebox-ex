/* Published games use the same catalog and permissions as the ROM download page. */
(() => {
  const list = document.getElementById('gameLibrary');
  const load = document.getElementById('loadGame');
  const notice = document.getElementById('libraryStatus');
  const upload = document.getElementById('rom');
  const progress = document.getElementById('status');
  // Bound browser allocation while allowing bundled sprite/fatality assets.
  const maxBytes = 128 * 1024 * 1024;
  // SDL listens for mouse-up on document and keyboard events on window.
  // Let the native select handle them without SDL cancelling their defaults.
  for (const type of ['mousedown', 'mouseup', 'click', 'keydown', 'keyup', 'keypress'])
    list.addEventListener(type, event => event.stopPropagation());
  let games = [];
  const auditInstance = Array.from(crypto.getRandomValues(new Uint8Array(16)), b => b.toString(16).padStart(2,'0')).join('');
  function auditEvent(event) {
    fetch('/api/browser/events', {method:'POST', credentials:'same-origin', keepalive:true,
      headers:{'Content-Type':'application/json'}, body:JSON.stringify({event,browser_instance:auditInstance})}).catch(()=>{});
  }
  document.addEventListener('uzenet-rom-change', () => auditEvent('rom_load_requested'));

  async function refresh() {
    try {
      const response = await fetch('/api/roms', {cache:'no-store', credentials:'same-origin'});
      if (response.status === 401 || response.status === 403)
        throw new Error('Sign in to browse the game library, or upload your own ROM.');
      if (!response.ok) throw new Error('Game library unavailable. You can still upload your own ROM.');
      const data = await response.json();
      games = (data.roms || []).filter(game => /\.(uze|hex)$/i.test(game.file_name) &&
        Number.isSafeInteger(game.file_size) && game.file_size > 0 && game.file_size <= maxBytes &&
        Number.isSafeInteger(game.id) && /^[0-9a-f]{64}$/.test(game.sha256));
      list.replaceChildren();
      for (const game of games) {
        const option = document.createElement('option');
        option.value = String(game.id);
        option.textContent = `${game.title} — ${game.version || 'build ' + game.build} (${(game.file_size/1048576).toFixed(1)} MiB)`;
        list.appendChild(option);
      }
      notice.textContent = games.length ? '' : 'No browser-compatible games are published yet. You can upload your own ROM.';
    } catch (error) {
      games = []; list.replaceChildren(); notice.textContent = error.message;
    }
    list.disabled = !games.length;
    load.disabled = !games.length || !Module.ready;
  }

  load.addEventListener('click', async () => {
    const game = games.find(item => String(item.id) === list.value);
    if (!game || !Module.ready) return;
    if (game.room_rom_id === 'UNOS0001' && !location.pathname.startsWith('/try/unos/')) { location.href='/try/unos/'; return; }
    load.disabled = list.disabled = upload.disabled = true;
    document.dispatchEvent(new CustomEvent('uzenet-rom-change', {detail:{roomRomId:game.room_rom_id}}));
    try {
      progress.textContent = `Downloading ${game.title}: 0%`;
      const response = await fetch(`/api/roms/${game.id}/download`, {credentials:'same-origin'});
      if (!response.ok) throw new Error(`Could not download ${game.title}. Reload the library or sign in and try again.`);
      const bytes = new Uint8Array(game.file_size);
      const reader = response.body.getReader();
      let offset = 0, lastPercent = -1;
      while (true) {
        const {done,value} = await reader.read();
        if (done) break;
        if (offset + value.length > bytes.length) { await reader.cancel(); throw new Error('Download size changed. Reload the page for the current release.'); }
        bytes.set(value, offset); offset += value.length;
        const percent = Math.floor(offset * 100 / bytes.length);
        if (percent !== lastPercent) {
          progress.textContent = `Downloading ${game.title}: ${percent}% (${(bytes.length/1048576).toFixed(1)} MiB)`;
          lastPercent = percent;
        }
      }
      if (offset !== bytes.length) throw new Error('Download was incomplete. Please try again.');
      progress.textContent = `Checking ${game.title} download…`;
      const hash = Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256', bytes)), b=>b.toString(16).padStart(2,'0')).join('');
      if (hash !== game.sha256) throw new Error('Download verification failed. Reload the page and try again.');
      const path = '/user/roms/' + game.file_name.replace(/[^a-zA-Z0-9_.-]/g, '_');
      if (Module.installBundledFiles) Module.installBundledFiles(bytes, '/user/roms');
      Module.FS.writeFile(path, bytes);
      if (!Module.ccall('mainui_load_rom_file', 'number', ['string'], [path])) throw new Error('The emulator could not load this ROM.');
      upload.value = '';
      progress.textContent = game.room_rom_id === 'UZRADIO1'
        ? `Loaded ${game.title} — click Play as guest or Connect online.`
        : `Loaded ${game.title} — press Enter to start. Connect online for UzeNet matches.`;
      Module.canvas.focus({preventScroll:true});
      try { await Module.flushStorage(); }
      catch (_) { progress.textContent += ' Browser storage is full; this session can still play.'; }
    } catch (error) {
      progress.textContent = error.message || 'The game could not be loaded. Please try again.';
    } finally { load.disabled = list.disabled = false; upload.disabled = false; }
  });
  refresh();
  function ready() {
    if (!Module.ready) { requestAnimationFrame(ready); return; }
    auditEvent('emulator_started');
    load.disabled = !games.length;
  }
  ready();
})();
