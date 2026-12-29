(() => {
  const root = document.documentElement;
  const themeBtn = document.getElementById('themeToggle');
  const saved = localStorage.getItem('dogsc_site_theme');
  if (saved === 'light' || saved === 'dark') {
    root.setAttribute('data-theme', saved);
  }
  const updateThemeBtn = () => {
    if (!themeBtn) return;
    const isDark = root.getAttribute('data-theme') === 'dark' ||
      (!root.getAttribute('data-theme') && window.matchMedia('(prefers-color-scheme: dark)').matches);
    const labelDark = themeBtn.getAttribute('data-label-light') || '浅色';
    const labelLight = themeBtn.getAttribute('data-label-dark') || '深色';
    themeBtn.textContent = isDark ? labelDark : labelLight;
  };
  updateThemeBtn();
  if (themeBtn) {
    themeBtn.addEventListener('click', () => {
      const isDark = root.getAttribute('data-theme') === 'dark' ||
        (!root.getAttribute('data-theme') && window.matchMedia('(prefers-color-scheme: dark)').matches);
      const next = isDark ? 'light' : 'dark';
      root.setAttribute('data-theme', next);
      localStorage.setItem('dogsc_site_theme', next);
      updateThemeBtn();
    });
  }

  // Interactive preview stage tabs
  const tabs = document.querySelectorAll('.stage-tab');
  const canvasWrap = document.getElementById('stageCanvasWrap');
  const fpsBadge = document.getElementById('stageFpsBadge');
  tabs.forEach((tab) => {
    tab.addEventListener('click', () => {
      tabs.forEach((t) => t.classList.remove('active'));
      tab.classList.add('active');
      const mode = tab.getAttribute('data-mode');
      if (canvasWrap) {
        canvasWrap.classList.toggle('mode-wallpaper', mode === 'wallpaper');
      }
      if (fpsBadge) {
        fpsBadge.textContent = tab.getAttribute('data-badge') || fpsBadge.textContent;
      }
    });
  });

  // Apple-style subtle scroll reveal
  const nodes = document.querySelectorAll('.reveal');
  if ('IntersectionObserver' in window) {
    const io = new IntersectionObserver((entries) => {
      entries.forEach((e) => {
        if (e.isIntersecting) {
          e.target.classList.add('in');
          io.unobserve(e.target);
        }
      });
    }, { threshold: 0.12 });
    nodes.forEach((n) => io.observe(n));
  } else {
    nodes.forEach((n) => n.classList.add('in'));
  }
})();
