// SPDX-License-Identifier: MIT
'use strict';
const el = id => document.getElementById(id);
const zh = document.documentElement.lang === 'zh-CN';
const bits = [...document.querySelectorAll('.bit')];
// Same example as tests/test_lookup.c, with the high bit consumed first.
function trace() {
  const word = bits.map(b => b.textContent).join('');
  const x = Number(word[0]), index = parseInt(word, 2);
  const states = [1280, 256, 1536 + x, 512 + x, index];
  const reads = ['—', word[0], '—', word.slice(1)];
  el('next').textContent = index;
  [...el('steps').rows].forEach((row, i) => {
    row.cells[0].textContent = states[i];
    row.cells[2].textContent = reads[i];
    row.cells[3].textContent = states[i + 1];
  });
}
bits.forEach(b => b.addEventListener('click', () => {
  const on = b.textContent === '0';
  b.textContent = on ? '1' : '0';
  b.setAttribute('aria-pressed', String(on));
  trace();
}));
function fmt(n, digits = 0) {
  return n.toLocaleString('en-US', {minimumFractionDigits: digits, maximumFractionDigits: digits});
}
function compare() {
  const input = el('input').value;
  const key = [el('cpu').value, input, el('block').value].join('-');
  const m = measurements[key];
  const max = Math.max(m.dhc[2], m.fse[2]);
  for (const codec of ['dhc', 'fse']) {
    const [bytes, enc, dec] = m[codec];
    el(codec + 'Bar').style.width = (dec / max * 100) + '%';
    el(codec + 'Speed').textContent = fmt(dec, 1);
    el(codec + 'Enc').textContent = fmt(enc, 1);
    el(codec + 'Size').textContent = fmt(bytes);
    el(codec + 'Bpb').textContent = fmt(bytes * 8 / m.n, 5);
  }
  el('factor').textContent = fmt(m.dhc[2] / m.fse[2], 2) + '×';
  el('n').textContent = zh ? '输入 ' + fmt(m.n) + ' 字节' : fmt(m.n) + ' input bytes';
  const delta = m.dhc[0] - m.fse[0], amount = fmt(Math.abs(delta));
  const info = input === 'prob80'
    ? (zh ? '合成数据中约 80% 的字节取值相同。' : 'One symbol accounts for about 80% of this synthetic input. ')
    : (zh ? '每个文件都从新块开始。' : 'Each of the 12 files starts a new block. ');
  el('caveat').textContent = info + (zh
    ? 'DHC 的块输出比 FSE ' + (delta > 0 ? '多 ' : '少 ') + amount + ' 字节。'
    : 'DHC produced ' + amount + (delta > 0 ? ' more' : ' fewer') + ' block bytes than FSE.');
  el('raw').href = 'https://github.com/yegd/DualHuffmanCoding/blob/main/docs/benchmarks/6b4f9c9/' + key + '.json';
}
['cpu','block','input'].forEach(id => el(id).addEventListener('change', compare));
compare();
const copy = el('copy');
const initial = copy.textContent;
let reset;
copy.addEventListener('click', async () => {
  clearTimeout(reset);
  try {
    await navigator.clipboard.writeText(el('commands').textContent);
    copy.textContent = zh ? '已复制' : 'Copied';
  } catch {
    const range = document.createRange();
    range.selectNodeContents(el('commands'));
    window.getSelection().removeAllRanges();
    window.getSelection().addRange(range);
    copy.textContent = zh ? '请手动复制' : 'Copy selection';
  }
  reset = setTimeout(() => { copy.textContent = initial; }, 2200);
});
