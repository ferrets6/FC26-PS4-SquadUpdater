/**
 * Teams and kits of a squad DB — TypeScript port of squad_contents() and
 * new_content() from main.py.
 *
 * A game that is too old has no name, crest or kits for a team added later:
 * comparing the teams of two DBs tells when squads may need a game update.
 */

interface Field { offset: number; bits: number }

interface Table {
  /** Position and size of every row. */
  rows: { start: number; size: number }[];
  /** Fields by their 4-letter code. */
  fields: Map<string, Field>;
}

const latin1 = new TextDecoder("latin1");
const utf8   = new TextDecoder();

function readTable(db: Uint8Array, name: string): Table {
  const view  = new DataView(db.buffer, db.byteOffset, db.byteLength);
  const code  = (pos: number) => latin1.decode(db.subarray(pos, pos + 4));
  const count = view.getUint32(16, true);
  const base  = 24 + count * 8 + 4;

  for (let i = 0; i < count; i++) {
    if (code(24 + i * 8) !== name) continue;
    const pos     = base + view.getUint32(28 + i * 8, true);
    const size    = view.getUint32(pos + 4, true);
    const nRows   = view.getUint16(pos + 18, true);
    const nFields = db[pos + 24];
    const fields  = new Map<string, Field>();
    for (let f = 0; f < nFields; f++) {
      const p = pos + 36 + f * 16;
      fields.set(code(p + 8), { offset: view.getUint32(p + 4, true), bits: view.getUint32(p + 12, true) });
    }
    const first = pos + 36 + nFields * 16;
    return { fields, rows: Array.from({ length: nRows }, (_, r) => ({ start: first + r * size, size })) };
  }
  throw new Error(`Table ${name} not found in the squads`);
}

/** Numeric values of a field, one for each row. */
function numbers(db: Uint8Array, table: Table, name: string): number[] {
  const field = table.fields.get(name);
  if (!field) throw new Error(`Field ${name} not found in the squads`);
  return table.rows.map(({ start }) => {
    let value = 0;
    for (let b = 0; b < field.bits; b++) {
      const bit = field.offset + b;
      if (db[start + (bit >> 3)] & (1 << (bit & 7))) value += 2 ** b;
    }
    return value;
  });
}

function readTeams(db: Uint8Array): Map<number, string> {
  const table = readTable(db, "lyxL");
  const name  = table.fields.get("AUsv");
  if (!name) throw new Error("Team names not found in the squads");
  const ids   = numbers(db, table, "mCXg");
  return new Map(table.rows.map(({ start, size }, i) => {
    const text = db.subarray(start + (name.offset >> 3), start + size);
    const end  = text.indexOf(0);
    return [ids[i], utf8.decode(end < 0 ? text : text.subarray(0, end))];
  }));
}

/** Names of the teams that newDb has and oldDb does not. */
export function newTeams(oldDb: Uint8Array, newDb: Uint8Array): string[] {
  const known = readTeams(oldDb);
  return [...readTeams(newDb)].filter(([id]) => !known.has(id)).map(([, name]) => name).sort();
}

/** "1 new team (Name)", listing at most five names. */
export function describeTeams(teams: string[]): string {
  const names = teams.slice(0, 5).join(", ") + (teams.length > 5 ? ", …" : "");
  return `${teams.length} new team${teams.length === 1 ? "" : "s"} (${names})`;
}
