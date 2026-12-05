/* RadioChat UI translations. The source language is Russian: the Russian sentence itself is the key,
 * `{0}`, `{1}` ... are placeholders. A language file (lang-en.js, lang-de.js) adds a dictionary
 * "Russian key -> translation"; Russian needs none. Switching the language never reloads the page:
 * the dictionary is loaded with a <script> tag and the views are drawn again.
 * Texts that come from the radio (names, messages) are never translated. */
'use strict';
(() => {
  const LANGS = [
    { id: 'ru', name: 'Русский', locale: 'ru-RU' },
    { id: 'en', name: 'English', locale: 'en-GB' },
    { id: 'de', name: 'Deutsch', locale: 'de-DE' }
  ];
  const dicts = {};
  const state = { lang: 'ru' };

  function T(key, ...args) {
    const d = dicts[state.lang];
    let s = d && Object.prototype.hasOwnProperty.call(d, key) ? d[key] : key;
    if (args.length) s = s.replace(/\{(\d+)\}/g, (m, i) => (args[i] === undefined || args[i] === null ? '' : String(args[i])));
    return s;
  }

  // the language of the phone, when the user has not chosen one
  function detect() {
    const l = String((navigator.languages && navigator.languages[0]) || navigator.language || 'en').toLowerCase();
    if (l.startsWith('ru') || l.startsWith('uk') || l.startsWith('be')) return 'ru';
    if (l.startsWith('de')) return 'de';
    return 'en';
  }

  function load(lang) {
    return new Promise((resolve) => {
      if (lang === 'ru' || dicts[lang]) { resolve(true); return; }
      const s = document.createElement('script');
      s.src = '/lang-' + lang + '.js';
      s.onload = () => resolve(!!dicts[lang]);
      s.onerror = () => resolve(false);
      document.head.appendChild(s);
    });
  }

  // pref: 'auto' | 'ru' | 'en' | 'de'. Resolves with the language that is now active.
  async function use(pref) {
    let lang = pref === 'auto' || !LANGS.some((l) => l.id === pref) ? detect() : pref;
    if (!(await load(lang))) lang = 'ru';                 // a missing file must never leave the page without text
    state.lang = lang;
    document.documentElement.setAttribute('lang', lang);
    return lang;
  }

  window.RCI18n = {
    LANGS,
    add(lang, dict) { dicts[lang] = dict; },
    use,
    get lang() { return state.lang; },
    locale() { return (LANGS.find((l) => l.id === state.lang) || LANGS[0]).locale; },
    has(lang) { return lang === 'ru' || !!dicts[lang]; }
  };
  window.RC_T = T;
})();
