// Погода для колонки: геокодирование и текущая погода через open-meteo (без ключа).
const TTL_MS = 15 * 60 * 1000;
const cache = new Map(); // город -> { at, data }

export async function getWeather(city) {
  const name = city || 'Москва';
  const hit = cache.get(name);
  if (hit && Date.now() - hit.at < TTL_MS) return hit.data;

  const geo = await fetchJson(
    `https://geocoding-api.open-meteo.com/v1/search?name=${encodeURIComponent(name)}&count=1&language=ru`,
  );
  const place = geo.results?.[0];
  if (!place) throw new Error(`город не найден: ${name}`);

  const fc = await fetchJson(
    `https://api.open-meteo.com/v1/forecast?latitude=${place.latitude}&longitude=${place.longitude}` +
      '&current=temperature_2m,weather_code&timezone=auto',
  );
  const data = {
    city: place.name,
    temp: Math.round(fc.current.temperature_2m),
    code: fc.current.weather_code,
  };
  cache.set(name, { at: Date.now(), data });
  return data;
}

async function fetchJson(url) {
  const ctrl = new AbortController();
  const timer = setTimeout(() => ctrl.abort(), 5000);
  try {
    const r = await fetch(url, { signal: ctrl.signal });
    if (!r.ok) throw new Error(`HTTP ${r.status}`);
    return await r.json();
  } finally {
    clearTimeout(timer);
  }
}