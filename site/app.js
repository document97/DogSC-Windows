(() => {
  const icons = Array.from(document.querySelectorAll('.morph-icon'));
  const dockBtns = Array.from(document.querySelectorAll('.dock-btn'));
  const storyText = document.getElementById('storyText');
  const storyDot = document.getElementById('storyDot');
  const halo = document.getElementById('morphHalo');
  if (!icons.length) return;

  let current = 0;
  let timer = null;

  const show = (nextIndex) => {
    const prev = current;
    current = (nextIndex + icons.length) % icons.length;
    icons.forEach((el, idx) => {
      el.classList.remove('active', 'leaving');
      if (idx === current) {
        el.classList.add('active');
      } else if (idx === prev && prev !== current) {
        el.classList.add('leaving');
      }
    });
    dockBtns.forEach((btn, idx) => {
      const on = idx === current;
      btn.classList.toggle('active', on);
      btn.setAttribute('aria-selected', on ? 'true' : 'false');
    });
    const activeEl = icons[current];
    const color = activeEl.getAttribute('data-color') || '#007aff';
    const haloColor = activeEl.getAttribute('data-halo') || 'rgba(0, 122, 255, 0.22)';
    const caption = activeEl.getAttribute('data-caption') || '';
    if (storyText) storyText.textContent = caption;
    if (storyDot) storyDot.style.background = color;
    if (halo) halo.style.setProperty('--halo', haloColor);
  };

  const startAuto = () => {
    stopAuto();
    timer = window.setInterval(() => show(current + 1), 2400);
  };
  const stopAuto = () => {
    if (timer) {
      window.clearInterval(timer);
      timer = null;
    }
  };

  dockBtns.forEach((btn, idx) => {
    btn.addEventListener('click', () => {
      show(idx);
      startAuto();
    });
  });

  show(0);
  if (!window.matchMedia('(prefers-reduced-motion: reduce)').matches) {
    startAuto();
  }
})();
