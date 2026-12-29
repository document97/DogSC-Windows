(() => {
  const tabs = Array.from(document.querySelectorAll('.deck-tab'));
  const panels = Array.from(document.querySelectorAll('.deck-panel'));
  const activate = (id) => {
    tabs.forEach((t) => {
      const on = t.getAttribute('data-panel') === id;
      t.classList.toggle('active', on);
      t.setAttribute('aria-selected', on ? 'true' : 'false');
    });
    panels.forEach((p) => {
      const on = p.id === 'panel-' + id;
      p.classList.toggle('is-hidden', !on);
    });
  };
  tabs.forEach((tab) => {
    tab.addEventListener('click', () => activate(tab.getAttribute('data-panel')));
  });
})();
