/* Emoji for the composer panel and the twelve reactions. Reactions travel over the radio as a one-byte code (1..12, see
 * firmware/src/envelope.h): the ORDER of REACT is part of the protocol and must never change. */
'use strict';
(() => {
  const REACT = ['👍', '👎', '❤️', '😂', '😮', '😢', '🙏', '🔥', '🎉', '👏', '😡', '🤔'];
  const GROUPS = [
    { id: 'face', icon: '😀', list: ['😀', '😃', '😄', '😁', '😆', '😅', '😂', '🙂', '😉', '😊', '😍', '😘', '😋', '😎', '🤗', '🤔', '😐', '😴', '😮', '😢', '😭', '😡', '🥳', '😇'] },
    { id: 'hand', icon: '👍', list: ['👍', '👎', '👌', '✌️', '🤞', '🤝', '👏', '🙌', '🙏', '💪', '👋', '🤙', '✋', '👀', '🫡', '🤷'] },
    { id: 'heart', icon: '❤️', list: ['❤️', '🧡', '💛', '💚', '💙', '💜', '🖤', '💔', '💯', '🔥', '⭐', '✨', '🎉', '🎁', '✅', '❌', '⚠️', '❓', '❗', '💤'] },
    { id: 'obj', icon: '📻', list: ['📻', '📡', '🔋', '🔦', '🧭', '⛺', '🚗', '🚲', '✈️', '🏠', '⛰️', '🌲', '🌊', '☀️', '🌙', '⛈️', '❄️', '🍎', '🍞', '☕', '🍺', '🐶', '🐱', '🐻'] }
  ];
  window.RCEmoji = { REACT, GROUPS };
})();
