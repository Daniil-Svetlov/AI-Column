// Оценка качества ответов AI-Column: 20 вопросов с известными ответами.
// Запуск (Node 20+):
//   node eval_quality.js --agent deepseek
//   node eval_quality.js --agent qwen
//   node eval_quality.js --agent auto
// Опции: --url http://localhost:8090  --token <AUTH_TOKEN>  --path /api/ask
// Результат: results_<агент>.csv и доля верных ответов в консоли.
// Проверка автоматическая по ключевым словам. Ответ, содержащий ключевое слово, но неверный,
// засчитается ошибочно. Поэтому откройте CSV и исправьте колонку «верно» вручную, если нужно.
import fs from 'node:fs';

const args = {};
for (let i = 2; i < process.argv.length; i += 2) args[process.argv[i].replace(/^--/, '')] = process.argv[i + 1];
const url = args.url || 'http://localhost:8090';
const agent = args.agent || 'auto';
const path = args.path || '/api/ask';
const token = args.token || process.env.AUTH_TOKEN || '';

const QUESTIONS = [
  { q: 'Сколько будет 17 умножить на 3?', k: ['51'] },
  { q: 'Какая столица Франции?', k: ['париж'] },
  { q: 'Сколько планет в Солнечной системе?', k: ['8', 'восемь'] },
  { q: 'Чему равен квадратный корень из 144?', k: ['12', 'двенадцать'] },
  { q: 'Кто написал роман «Война и мир»?', k: ['толстой'] },
  { q: 'Какой химический символ у золота?', k: ['au'] },
  { q: 'Сколько минут в трёх часах?', k: ['180', 'сто восемьдесят'] },
  { q: 'Какой язык программирования создал Гвидо ван Россум?', k: ['python', 'питон'] },
  { q: 'Сколько будет 2 в десятой степени?', k: ['1024'] },
  { q: 'Какая самая большая планета Солнечной системы?', k: ['юпитер'] },
  { q: 'Сколько сторон у шестиугольника?', k: ['6', 'шесть'] },
  { q: 'В каком году началась Великая Отечественная война?', k: ['1941'] },
  { q: 'Что больше: три четверти или две трети?', k: ['три четверти', '3/4'] },
  { q: 'Какой газ нужен человеку для дыхания?', k: ['кислород'] },
  { q: 'Сколько будет 15 процентов от 200?', k: ['30', 'тридцать'] },
  { q: 'Какой город является столицей Татарстана?', k: ['казан'] },
  { q: 'Какая река самая длинная в Европе?', k: ['волг'] },
  { q: 'Как по-русски переводится слово cat?', k: ['кош'] },
  { q: 'Сколько будет 1000 минус 287?', k: ['713'] },
  { q: 'Сколько будет 12 умножить на 12?', k: ['144'] },
];

async function ask(text) {
  const t0 = Date.now();
  const headers = { 'Content-Type': 'application/json' };
  if (token) headers['x-api-key'] = token;
  try {
    const r = await fetch(url + path, { method: 'POST', headers, body: JSON.stringify({ text, agent }) });
    const j = await r.json();
    return { reply: String(j.reply ?? j.error ?? ''), used: j.agent ?? '', ms: Date.now() - t0 };
  } catch (e) {
    return { reply: `ОШИБКА: ${e.message}`, used: '', ms: Date.now() - t0 };
  }
}

const esc = (s) => `"${String(s).replace(/"/g, '""').replace(/\s+/g, ' ')}"`;
const rows = [['n', 'вопрос', 'ожидаем', 'ответ', 'агент', 'мс', 'верно']];
const times = [];
let ok = 0;

for (let i = 0; i < QUESTIONS.length; i++) {
  const { q, k } = QUESTIONS[i];
  const r = await ask(q);
  const low = r.reply.toLowerCase();
  const correct = k.some((w) => low.includes(w.toLowerCase())) ? 1 : 0;
  ok += correct;
  times.push(r.ms);
  rows.push([i + 1, q, k.join(' | '), r.reply, r.used, r.ms, correct]);
  console.log(`${String(i + 1).padStart(2)}. ${correct ? 'верно ' : 'ошибка'}  ${r.ms} мс  ${q}`);
}

const file = `results_${agent}.csv`;
fs.writeFileSync(file, '\ufeff' + rows.map((r) => r.map(esc).join(';')).join('\n'), 'utf8');
const sorted = [...times].sort((a, b) => a - b);
const median = sorted[Math.floor(sorted.length / 2)];
console.log(`\nАгент: ${agent}. Верных ответов: ${ok} из ${QUESTIONS.length} (${Math.round((100 * ok) / QUESTIONS.length)}%)`);
console.log(`Медианное время ответа: ${median} мс. Подробности: ${file}`);
