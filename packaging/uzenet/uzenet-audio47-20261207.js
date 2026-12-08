/* Same-origin authenticated browser sessions. ROMs and saves remain local. */
(() => {
  const button = document.getElementById('online');
  const guest = document.getElementById('guest');
  fetch('/api/config', {cache:'no-store'}).then(r=>r.json()).then(c=>{guest.hidden=!c.browser_guests;}).catch(()=>{});
  const status = document.getElementById('networkStatus');
  let socket = null, pending = [], connected = false;
  let radioRetryTimer = null, radioRetries = 0, lastGuest = false;
  let localFirmware = false;
  let radio = false, stud = false, farkle = false, holdem = false, connectFour = false, reversi = false, fujinet = false;
  let radioRx = [], radioRxOffset = 0;
  function drainRadio() {
    while (radioRxOffset < radioRx.length) {
      if (!Module._web_uart_push(radioRx[radioRxOffset])) break;
      radioRxOffset++;
    }
    if (radioRxOffset === radioRx.length) { radioRx = []; radioRxOffset = 0; }
  }
  let canReset = false, resetting = false;
  let lastError = '', waitingSince = 0, waitingOp = 0;
  const errors = {
    1:'The game sent an invalid network request.', 2:'Network requests arrived out of sequence.',
    3:'The match is unavailable or has ended. Reconnect and select UzeNet again.',
    4:'The server or peer connection failed.', 5:'The session reached its limit. Start a new match.',
    6:'Game states diverged. Both players should use the same ROM build.',
    7:'The players could not agree on network settings.', 8:'Player or match information was invalid.',
    9:'The match ended or another player left.', 10:'The players could not synchronize.',
    11:'The session timed out while waiting for another player.'
  };
  function observer(receive) {
    let frame = [], escaped = false, started = false;
    return byte => {
      if (byte === 126) {
        if (started && frame.length >= 4) {
          let crc = 0;
          for (const value of frame) {
            crc ^= value;
            for (let i=0;i<8;i++) crc = ((crc<<1) ^ (crc&128 ? 7 : 0)) & 255;
          }
          if (crc === 0) {
            if (!receive && frame[0] === 0x30) {
              if (!waitingSince) waitingSince = Date.now();
              waitingOp = frame[2];
              if (waitingOp === 1) lastError = '';
            } else if (receive && frame[0] === 0xb1) {
              waitingSince = 0;
              if (frame[2] & 0x10) {
                lastError = `UzeNet E${frame[3]}: ${errors[frame[3]] || 'The match failed.'}`;
                status.textContent = lastError + ' Reconnect before trying another match.';
              } else if (!lastError && frame[2] & 0x80) {
                const text = 'Online â€” match connected. Keep this tab visible during play.';
                if (status.textContent !== text) status.textContent = text;
              }
            }
          }
        }
        frame = []; escaped = false; started = true; return;
      }
      if (!started) return;
      if (escaped) { byte ^= 32; escaped = false; }
      else if (byte === 125) { escaped = true; return; }
      if (frame.length < 32) frame.push(byte); else started = false;
    };
  }
  let watchTx = observer(false), watchRx = observer(true);
  setInterval(() => {
    if (connected && !lastError && waitingSince && Date.now()-waitingSince > 10000)
      status.textContent = waitingOp === 1 ? 'Waiting for a compatible player. Both players need the same ROM build.' :
        'Waiting for the other player. They may still be loading; keep both game tabs visible.';
  }, 1000);
  const metrics = {sent: 0, received: 0, packetsSent: 0, packetsReceived: 0};
  Module.uzenetMetrics = metrics;

  function disconnect(message) {
    clearTimeout(radioRetryTimer); radioRetryTimer = null;
    connected = false; pending = []; resetting = false; canReset = false;
    radioRx = []; radioRxOffset = 0;
    if (Module._web_uart_connect) Module._web_uart_connect(0);
    const old = socket; socket = null;
    if (old) old.close();
    button.textContent = 'Connect online';
    waitingSince = 0;
    watchTx = observer(false); watchRx = observer(true);
    status.textContent = (lastError ? lastError + ' ' : '') + (message || 'Offline. Connect before choosing UzeNet in your game.');
  }
  function retryRadio(message, keepRadioCpu = false) {
    const eligible = radio && !stud && !farkle && !holdem && !connectFour && !reversi && !fujinet;
    disconnect(message);
    if (!eligible || radioRetries >= 3) return;
    const delay = [2000, 5000, 15000][radioRetries++];
    status.textContent = `${message} Reconnecting Radio (${radioRetries}/3)…`;
    radioRetryTimer = setTimeout(() => { radioRetryTimer = null; connectOnline(lastGuest, true, keepRadioCpu); }, delay);
  }
  Module.uzenetByte = value => {
    if (!connected || !socket) return;
    if (radio) { pending.push(value); if(pending.length > 512) disconnect('Radio send queue full. Reconnect.'); return; }
    watchTx(value);
    if (localFirmware) { metrics.sent++; return; }
    pending.push(value);
    if (pending.length > 128) { disconnect('Invalid UART record. Reload the ROM before reconnecting.'); return; }
    if (value === 126 && pending.length > 1) {
      if (socket.bufferedAmount > 4096) { disconnect('Connection cannot keep up. Please reconnect.'); return; }
      socket.send(new Uint8Array(pending)); metrics.sent += pending.length; pending = [];
    }
  };
  Module.uzenetReply = value => { watchRx(value); metrics.received++; };
  Module.uzenetPacket = (kind, bytes) => {
    if (!connected || !socket || !localFirmware) return;
    if (socket.bufferedAmount > 65536) { disconnect('Connection cannot keep up. Please reconnect.'); return; }
    const record = new Uint8Array(bytes.length + 1);
    record[0] = kind; record.set(bytes, 1); socket.send(record); metrics.packetsSent++;
  };
  setInterval(() => {
    if (connected && radio) drainRadio();
    if (connected && radio && pending.length) {
      if (socket.bufferedAmount > 8192) { disconnect('Radio connection cannot keep up. Reconnect.'); return; }
      socket.send(new Uint8Array(pending)); metrics.sent += pending.length; pending = [];
    } else if (connected && localFirmware && !radio) Module._web_net_tick();
  }, 5);
  Module.uzenetReset = () => {
    if (radio && !stud && !farkle && !holdem && !connectFour && !reversi && !fujinet) {
      retryRadio('Radio is reopening its connection.', true); return;
    }
    if (!socket || !localFirmware || !canReset) {
      disconnect('The game closed its network session. Connect online to start another match.'); return;
    }
    if (resetting) return;
    resetting = true; connected = false; pending = []; waitingSince = 0; lastError = '';
    watchTx = observer(false); watchRx = observer(true);
    Module._web_uart_connect(0);
    status.textContent = 'Leaving the previous matchâ€¦';
    socket.send(new Uint8Array([3]));
  };
  async function connectOnline(asGuest = false, retry = false, keepRadioCpu = false) {
    clearTimeout(radioRetryTimer); radioRetryTimer = null;
    if (!retry) radioRetries = 0;
    lastGuest = asGuest;
    if (socket) { disconnect(); return; }
    button.disabled = guest.disabled = true;
    try {
      let user = {};
      if (!asGuest) {
      const response = await fetch('/api/me', {credentials: 'same-origin', cache: 'no-store'});
      if (!response.ok) throw new Error('Sign in first using the Account link, then return here.');
      user = await response.json();
      }
      lastError = '';
      status.textContent = 'Connecting to UzeNetâ€¦';
      localFirmware = typeof Module._web_net_receive === 'function';
      const packetPath = localFirmware && !radio ? '/browser/packets' : '/browser/ws';
      const ws = new WebSocket((location.protocol === 'https:' ? 'wss://' : 'ws://') + location.host + packetPath);
      socket = ws; ws.binaryType = 'arraybuffer';
      if (radio && !Module._web_uart_radio) throw new Error('Reload this page to update Radio support.');
      if (Module._web_uart_radio) Module._web_uart_radio(radio ? 1 : 0);
      ws.onopen = () => ws.send(JSON.stringify({...asGuest ? {guest:true} : {csrf: user.csrf_token},
        protocol: radio ? (fujinet ? 'fujinet-v1' : reversi ? 'reversi-v1' : connectFour ? 'connect-four-v1' : holdem ? 'holdem-v1' : farkle ? 'farkle-v1' : stud ? 'stud-v1' : 'radio-v1') : localFirmware ? 'packets-v1' : 'uart-v4'}));
      ws.onmessage = event => {
        if (socket !== ws) return;
        if (typeof event.data === 'string') {
          const info = JSON.parse(event.data);
          if (info.status === 'reset' && resetting) {
            resetting = false; connected = true; Module._web_uart_connect(1);
            status.textContent = 'Online â€” ready for another match. Select UzeNet in your game.';
            return;
          }
          if (info.status === 'connected') {
            Module.uzenetPlayerName = String(info.player || '');
            if (info.protocol !== (radio ? (fujinet ? 'fujinet-v1' : reversi ? 'reversi-v1' : connectFour ? 'connect-four-v1' : holdem ? 'holdem-v1' : farkle ? 'farkle-v1' : stud ? 'stud-v1' : 'radio-v1') : localFirmware ? 'packets-v1' : 'uart-v4')) { disconnect('Browser update required. Reload this page.'); return; }
            canReset = info.reset === true;
            // The cartridge can time out before the listener clicks Connect.
            // Start its bootstrap only after the browser's TLS link is ready.
            if (radio && !stud && !farkle && !holdem && !connectFour && !reversi && !fujinet) {
              Module._web_uart_connect(0);
              if (!keepRadioCpu && (!Module._main_web_restart_radio || !Module._main_web_restart_radio())) {
                disconnect('Reload this page and load Radio again to update its connection support.'); return;
              }
            }
            connected = true; Module._web_uart_connect(1);
            button.textContent = 'Disconnect';
            status.textContent = fujinet ? `Connected as ${info.player} - FujiNet game is online. Press START in the game if it asks to retry.` : reversi ? `Connected as ${info.player} - Reversi is online. Press START in the game if it asks to retry.` : connectFour ? `Connected as ${info.player} - Connect Four is online. Press START in the game if it asks to retry.` : farkle ? `Connected as ${info.player} - Fujirkle is online. Press START in the game if it asks to retry.` : (stud || holdem) ? `Connected as ${info.player} — Poker is online. Press START in the game if it asks to retry.` : radio ? `Connected as ${info.player} â€” Radio is online. Starting Radio automatically.` : `Connected as ${info.player} â€” choose UzeNet in your game. Browser traffic uses the relay.`;
            Module.canvas.focus({preventScroll:true});
          }
        } else {
          if (resetting) return;
          const bytes = new Uint8Array(event.data);
          if (radio) {
            if (radioRx.length-radioRxOffset+bytes.length > 65536) {
              disconnect('Radio cannot keep up. Keep this tab visible and reconnect.'); return;
            }
            if (radioRxOffset) { radioRx = radioRx.slice(radioRxOffset); radioRxOffset = 0; }
            for (const byte of bytes) radioRx.push(byte);
            metrics.received += bytes.length;
            drainRadio(); return;
          }
          if (localFirmware && !radio) {
            if (bytes.length < 2 || bytes.length > 73) { disconnect('Invalid network packet. Reconnect.'); return; }
            HEAPU8.set(bytes.subarray(1), Module._web_net_buffer());
            if (!Module._web_net_receive(bytes[0], bytes.length-1)) { disconnect('Invalid network response. Reconnect.'); return; }
            metrics.packetsReceived++; return;
          }
          for (const byte of bytes) {
            if (!radio) watchRx(byte);
            if (!Module._web_uart_push(byte)) { disconnect('UART queue full. Reload the ROM and reconnect.'); return; }
          }
          metrics.received += bytes.length;
        }
      };
      ws.onclose = event => {
        if (socket !== ws) return;
        const message = event.reason || 'The connection closed.';
        if ((connected || retry) && [1000,1001,1006,1011,1012].includes(event.code)) retryRadio(message);
        else disconnect(message + ' Connect again to retry.');
      };
      ws.onerror = () => { if (socket === ws) status.textContent = 'Connection interrupted; waiting for reconnect…'; };
    } catch (error) { disconnect(error.message); }
    finally { button.disabled = guest.disabled = false; }
  }
  button.addEventListener('click', () => connectOnline());
  guest.addEventListener('click', () => connectOnline(true));
  document.addEventListener('uzenet-rom-change', event => {
    disconnect('ROM changed. Connect online or as a guest.');
    stud = event?.detail?.roomRomId === 'FN5STUD1';
    fujinet = ['FUJITZEE','FNBATTLE','FNCHECK1','FNBACKGM','FNCHNCK1'].includes(event?.detail?.roomRomId);
    reversi = event?.detail?.roomRomId === 'FNREVRS1';
    connectFour = event?.detail?.roomRomId === 'FNCONN41';
    holdem = event?.detail?.roomRomId === 'FNHOLDEM';
    farkle = event?.detail?.roomRomId === 'FNFARKL1';
    radio = stud || farkle || holdem || connectFour || reversi || fujinet || event?.detail?.roomRomId === 'UZRADIO1';
  });
  document.getElementById('rom').addEventListener('change', async event => {
    disconnect('ROM changed. Connect online or as a guest.'); radio = false; stud = false; farkle = false; holdem = false; connectFour = false; reversi = false; fujinet = false;
    const file = event.target.files[0];
    if(file){
      const bytes = new Uint8Array(await file.slice(0,65536).arrayBuffer());
      const identity = new TextDecoder('latin1').decode(bytes);
      stud = identity.includes('UZROMID1FN5STUD1');
      fujinet = ['FUJITZEE','FNBATTLE','FNCHECK1','FNBACKGM','FNCHNCK1'].some(id => identity.includes('UZROMID1'+id));
      reversi = identity.includes('UZROMID1FNREVRS1');
      connectFour = identity.includes('UZROMID1FNCONN41');
      holdem = identity.includes('UZROMID1FNHOLDEM');
      farkle = identity.includes('UZROMID1FNFARKL1');
      radio = stud || farkle || holdem || connectFour || reversi || fujinet || identity.includes('UZROMID1UZRADIO1');
    }
  });
  window.addEventListener('pagehide', () => disconnect());
})();
