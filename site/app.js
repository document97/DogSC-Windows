(() => {
  const icons = Array.from(document.querySelectorAll('.morph-icon'));
  const halo = document.getElementById('morphHalo');
  if (!icons.length) return;

  let current = 0;
  const show = (nextIndex) => {
    const prev = current;
    current = (nextIndex + icons.length) % icons.length;
    icons.forEach((el, idx) => {
      el.classList.remove('active', 'leaving');
      if (idx === current) el.classList.add('active');
      else if (idx === prev && prev !== current) el.classList.add('leaving');
    });
    const haloColor = icons[current].getAttribute('data-halo');
    if (halo && haloColor) halo.style.setProperty('--halo', haloColor);
  };

  show(0);
  if (!window.matchMedia('(prefers-reduced-motion: reduce)').matches) {
    window.setInterval(() => show(current + 1), 1900);
  }
})();
