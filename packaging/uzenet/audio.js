/* Keep sound enabled by default; mute output without pausing emulation. */
(() => {
  const button = document.getElementById('audio');
  let context, processor, gain, muted = false, busy = false;
  function refresh() {
    const current = Module.SDL2?.audioContext;
    const output = Module.SDL2?.audio?.scriptProcessorNode;
    if (current !== context) {
      if (context) context.removeEventListener('statechange', refresh);
      if (gain) gain.disconnect();
      context = current; processor = gain = null;
      if (context) context.addEventListener('statechange', refresh);
    }
    if (context && output && output !== processor) {
      if (gain) gain.disconnect();
      processor = output;
      gain = context.createGain();
      gain.gain.value = muted ? 0 : 1;
      processor.disconnect();
      processor.connect(gain);
      gain.connect(context.destination);
    }
    const enabled = !!context && context.state === 'running' && !muted;
    button.textContent = enabled ? 'Disable audio' : 'Enable audio';
    button.disabled = busy || !context || !processor || context.state === 'closed';
  }
  button.onclick = async () => {
    refresh();
    if (button.disabled) return;
    const disable = context.state === 'running' && !muted;
    muted = disable;
    gain.gain.value = muted ? 0 : 1;
    busy = true;
    refresh();
    try {
      if (!disable) await context.resume();
      button.removeAttribute('title');
    } catch (_) {
      button.title = 'The browser could not enable sound. Click to try again.';
    } finally {
      busy = false;
      refresh();
      Module.canvas.focus({preventScroll:true});
    }
  };
  // SDL can replace its output node when audio settings change.
  setInterval(refresh, 100);
  refresh();
})();
