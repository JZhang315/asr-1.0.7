'use strict';
// Allow-list + parameter validation for game-server admin actions (PROTOCOL.md §7.5).
// Every action not listed here is rejected by the monitor before reaching the game server.

const str = (max, required = false) => ({ type: 'string', max, required });
const int = (min, max, required = false) => ({ type: 'int', min, max, required });
const bool = (required = false) => ({ type: 'bool', required });
const oneOf = (values, required = false) => ({ type: 'enum', values, required });

const ACTIONS = {
  announce: {
    label: 'Broadcast announcement',
    fields: { text: str(500, true) },
    destructive: () => false
  },
  city: {
    label: 'Update city',
    fields: { cityId: str(64, true), status: oneOf(['online', 'maintenance', 'closed']), capacity: int(0, 1000000), minLevel: int(0, 10000) },
    requireOneOf: ['status', 'capacity', 'minLevel'],
    destructive: (b) => b.status === 'maintenance' || b.status === 'closed'
  },
  facility: {
    label: 'Update facility',
    fields: { facilityId: str(64, true), open: bool(), capacity: int(0, 1000000), minLevel: int(0, 10000) },
    requireOneOf: ['open', 'capacity', 'minLevel'],
    destructive: (b) => b.open === false
  },
  disconnect: {
    label: 'Disconnect user',
    fields: { userId: int(1, Number.MAX_SAFE_INTEGER, true), reason: str(200) },
    destructive: () => true
  },
  suspend: {
    label: 'Suspend user',
    fields: { userId: int(1, Number.MAX_SAFE_INTEGER, true), minutes: int(1, 525600, true), reason: str(200) },
    destructive: () => true
  },
  unsuspend: {
    label: 'Lift suspension',
    fields: { userId: int(1, Number.MAX_SAFE_INTEGER, true) },
    destructive: () => false
  },
  maintenance: {
    label: 'Server maintenance mode',
    fields: { on: bool(true) },
    destructive: (b) => b.on === true
  },
  shutdown: {
    label: 'Graceful shutdown',
    fields: { graceSec: int(0, 3600, true) },
    destructive: () => true
  }
};

/** @returns {ok:true, params, destructive} | {ok:false, error} */
function validateAction(action, body) {
  const def = Object.prototype.hasOwnProperty.call(ACTIONS, action) ? ACTIONS[action] : null;
  if (!def) return { ok: false, error: `unknown action "${action}"` };
  if (!body || typeof body !== 'object' || Array.isArray(body)) return { ok: false, error: 'JSON object body required' };
  const params = {};
  for (const [name, spec] of Object.entries(def.fields)) {
    let v = body[name];
    if (v === undefined || v === null || v === '') {
      if (spec.required) return { ok: false, error: `${name} is required` };
      continue;
    }
    if (spec.type === 'string') {
      if (typeof v !== 'string') return { ok: false, error: `${name} must be a string` };
      v = v.trim();
      if (!v && spec.required) return { ok: false, error: `${name} is required` };
      if (v.length > spec.max) return { ok: false, error: `${name} too long (max ${spec.max})` };
      if (/[\u0000-\u001f\u007f]/.test(v)) return { ok: false, error: `${name} contains control characters` };
      if (!v) continue;
    } else if (spec.type === 'int') {
      if (typeof v === 'string' && /^-?\d+$/.test(v.trim())) v = Number(v);
      if (!Number.isSafeInteger(v) || v < spec.min || v > spec.max) return { ok: false, error: `${name} must be an integer ${spec.min}..${spec.max}` };
    } else if (spec.type === 'bool') {
      if (typeof v !== 'boolean') return { ok: false, error: `${name} must be true/false` };
    } else if (spec.type === 'enum') {
      if (!spec.values.includes(v)) return { ok: false, error: `${name} must be one of ${spec.values.join(', ')}` };
    }
    params[name] = v;
  }
  if (def.requireOneOf && !def.requireOneOf.some((k) => params[k] !== undefined)) {
    return { ok: false, error: `at least one of ${def.requireOneOf.join(', ')} is required` };
  }
  return { ok: true, params, destructive: def.destructive(params) };
}

module.exports = { ACTIONS, validateAction };
