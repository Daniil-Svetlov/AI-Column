// Заметки колонок. Хранятся в data/notes.json, чтобы пережить перезапуск сервера.
import fs from 'node:fs';
import path from 'node:path';

export class NotesStore {
  constructor({ file = path.resolve('data/notes.json'), logger } = {}) {
    this.file = file;
    this.log = logger;
    this.byDevice = new Map();
    this._load();
  }

  _load() {
    try {
      const raw = JSON.parse(fs.readFileSync(this.file, 'utf8'));
      for (const [dev, items] of Object.entries(raw)) this.byDevice.set(dev, items);
    } catch {
      // файла ещё нет — это нормально
    }
  }

  _save() {
    try {
      fs.mkdirSync(path.dirname(this.file), { recursive: true });
      fs.writeFileSync(this.file, JSON.stringify(Object.fromEntries(this.byDevice), null, 2));
    } catch (e) {
      this.log?.warn(`не смог сохранить заметки: ${e.message}`);
    }
  }

  add(deviceId, text) {
    const list = this.byDevice.get(deviceId) ?? [];
    list.push({ text, ts: Date.now() });
    if (list.length > 200) list.splice(0, list.length - 200);
    this.byDevice.set(deviceId, list);
    this._save();
  }

  /** Новые сверху. */
  list(deviceId, limit = 20) {
    return [...(this.byDevice.get(deviceId) ?? [])].reverse().slice(0, limit);
  }
}