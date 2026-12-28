'use strict';

// Pebble Headless Home Trigger — PebbleKit JS (phone side)
//
// Delegates all Google Home authentication, PIN handling, and API calls to the
// official `googlehome` Pebble plugin (no Internet permission required by this app).

var GOOGLE_HOME_PLUGIN_UUID = 'd93ea4f2-6bb2-4f51-a766-29dbe481c170';
var STORAGE_KEY = 'gh_trigger_config_v1';
var STORAGE_PREFS_KEY = 'gh_trigger_prefs_v1';

// AppMessage protocol constants (must match src/c/app.h)
var CMD = {
  EXECUTE: 1
};

var STATUS = {
  JS_READY: 1,
  DISPATCHING: 2,
  SUCCESS: 3,
  ERROR: 4,
  CONFIG_SYNC: 5
};

var MAX_MESSAGE_BYTES = 95;
var MAX_TARGET_NAME_BYTES = 47;
var MAX_ACTION_LABEL_BYTES = 35;

function log(msg) {
  console.log('[InstantAction] ' + msg);
}

// --- UTF-8 byte-safe string truncation ----------------------------------------

function utf8ByteLength(codePoint) {
  if (codePoint < 0x80) return 1;
  if (codePoint < 0x800) return 2;
  if (codePoint < 0x10000) return 3;
  return 4;
}

function clipUtf8(value, maxBytes) {
  var text = value == null ? '' : String(value).replace(/[\r\n]+/g, ' ').trim();
  var out = '';
  var used = 0;
  for (var i = 0; i < text.length; i++) {
    var code = text.charCodeAt(i);
    var ch = text.charAt(i);
    var cp = code;
    // Handle UTF-16 surrogate pairs so we never split an emoji/supplementary char
    if (code >= 0xD800 && code <= 0xDBFF && i + 1 < text.length) {
      var low = text.charCodeAt(i + 1);
      if (low >= 0xDC00 && low <= 0xDFFF) {
        cp = ((code - 0xD800) << 10) + (low - 0xDC00) + 0x10000;
        ch = text.slice(i, i + 2);
        i++;
      }
    }
    var n = utf8ByteLength(cp);
    if (used + n > maxBytes) {
      // Append ASCII "..." if there is room
      if (maxBytes >= 3) {
        while (out.length > 0 && used + 3 > maxBytes) {
          var lastCode = out.charCodeAt(out.length - 1);
          var dropChars = 1;
          var dropCp = lastCode;
          if (lastCode >= 0xDC00 && lastCode <= 0xDFFF && out.length >= 2) {
            var hi = out.charCodeAt(out.length - 2);
            if (hi >= 0xD800 && hi <= 0xDBFF) {
              dropChars = 2;
              dropCp = ((hi - 0xD800) << 10) + (lastCode - 0xDC00) + 0x10000;
            }
          }
          out = out.slice(0, out.length - dropChars);
          used -= utf8ByteLength(dropCp);
        }
        out += '...';
      }
      break;
    }
    out += ch;
    used += n;
  }
  return out;
}

// --- Serialized AppMessage outbox queue ---------------------------------------

var outbox = [];
var outboxBusy = false;

function sendToWatch(payload, onDone) {
  outbox.push({ payload: payload, onDone: onDone });
  pumpOutbox();
}

function pumpOutbox() {
  if (outboxBusy || outbox.length === 0) return;
  outboxBusy = true;
  var entry = outbox[0];
  var attempts = 0;

  function finish(ok) {
    outbox.shift();
    outboxBusy = false;
    if (entry.onDone) {
      try { entry.onDone(ok); } catch (e) { log('onDone error: ' + e); }
    }
    pumpOutbox();
  }

  function attempt() {
    attempts++;
    try {
      Pebble.sendAppMessage(
        entry.payload,
        function () { finish(true); },
        function (err) {
          if (attempts < 3) {
            setTimeout(attempt, 250 * attempts);
          } else {
            log('sendAppMessage failed: ' + JSON.stringify(err));
            finish(false);
          }
        }
      );
    } catch (e) {
      log('sendAppMessage threw: ' + e);
      finish(false);
    }
  }

  attempt();
}

function formatActionLabel(cfg) {
  if (!isValidConfig(cfg)) return '';
  var args = cfg.args || {};
  switch (cfg.action) {
    case 'toggle_power': return 'Toggle On / Off';
    case 'turn_on': return 'Turn On';
    case 'turn_off': return 'Turn Off';
    case 'toggle_lock': return 'Toggle Lock';
    case 'lock': return 'Lock';
    case 'unlock': return 'Unlock';
    case 'toggle_mute': return 'Toggle Mute';
    case 'set_muted': return args.muted !== false ? 'Mute' : 'Unmute';
    case 'set_brightness': {
      var pct = parseInt(args.brightness_pct, 10);
      if (isNaN(pct)) pct = 100;
      return 'Brightness ' + pct + '%';
    }
    case 'media_control': {
      var cmd = String(args.command || 'pause').toLowerCase();
      return 'Media: ' + cmd.charAt(0).toUpperCase() + cmd.slice(1);
    }
    case 'activate_scene': return 'Activate Scene';
    case 'run_automation': return 'Run Automation';
    default: return String(cfg.action || '');
  }
}

function loadPrefs() {
  try {
    var raw = localStorage.getItem(STORAGE_PREFS_KEY);
    if (!raw) return { menuAutoRun: false, colorBacklight: true };
    var parsed = JSON.parse(raw);
    return {
      menuAutoRun: !!(parsed && parsed.menuAutoRun),
      colorBacklight: !parsed || parsed.colorBacklight !== false
    };
  } catch (e) {
    return { menuAutoRun: false, colorBacklight: true };
  }
}

function savePrefs(prefs) {
  var current = loadPrefs();
  var normalized = {
    menuAutoRun: prefs && typeof prefs.menuAutoRun === 'boolean' ? prefs.menuAutoRun : current.menuAutoRun,
    colorBacklight: prefs && typeof prefs.colorBacklight === 'boolean' ? prefs.colorBacklight : current.colorBacklight
  };
  localStorage.setItem(STORAGE_PREFS_KEY, JSON.stringify(normalized));
  return normalized;
}

function sendStatus(status, stage, message, targetName, extras) {
  var payload = {
    KEY_STATUS: status
  };
  if (stage) {
    payload.KEY_ERROR_STAGE = clipUtf8(stage, 15);
  }
  if (message != null && message !== '') {
    payload.KEY_MESSAGE = clipUtf8(message, MAX_MESSAGE_BYTES);
  }
  if (targetName !== undefined && targetName !== null && (targetName !== '' || (extras && extras.syncEmpty))) {
    payload.KEY_TARGET_NAME = clipUtf8(targetName, MAX_TARGET_NAME_BYTES);
  }
  if (extras) {
    if (extras.actionLabel !== undefined && (extras.actionLabel !== '' || extras.syncEmpty)) {
      payload.KEY_ACTION_LABEL = clipUtf8(extras.actionLabel, MAX_ACTION_LABEL_BYTES);
    }
    if (typeof extras.menuAutoRun === 'boolean') {
      payload.KEY_MENU_AUTO_RUN = extras.menuAutoRun ? 1 : 0;
    }
    if (typeof extras.colorBacklight === 'boolean') {
      payload.KEY_COLOR_BACKLIGHT = extras.colorBacklight ? 1 : 0;
    }
  }
  sendToWatch(payload);
}

function syncSettingsToWatch(status) {
  var cfg = loadConfig();
  var prefs = loadPrefs();
  var valid = isValidConfig(cfg);
  var targetName = valid ? (cfg.targetName || cfg.automationName || '') : '';
  var actionLabel = valid ? formatActionLabel(cfg) : '';
  sendStatus(status, '', '', targetName, {
    syncEmpty: true,
    actionLabel: actionLabel,
    menuAutoRun: prefs.menuAutoRun,
    colorBacklight: prefs.colorBacklight
  });
}

// --- Config persistence -------------------------------------------------------

function loadConfig() {
  try {
    var raw = localStorage.getItem(STORAGE_KEY);
    if (!raw) return null;
    var parsed = JSON.parse(raw);
    if (!parsed || typeof parsed !== 'object') return null;
    return parsed;
  } catch (e) {
    log('Failed to parse saved config: ' + e);
    return null;
  }
}

function saveConfig(cfg) {
  localStorage.setItem(STORAGE_KEY, JSON.stringify(cfg));
}

function clearConfig() {
  localStorage.removeItem(STORAGE_KEY);
}

function isValidConfig(cfg) {
  if (!cfg || typeof cfg !== 'object') return false;
  if (!cfg.action || typeof cfg.action !== 'string') return false;
  if (cfg.action === 'run_automation') {
    return typeof (cfg.automationName || cfg.targetName) === 'string' &&
           (cfg.automationName || cfg.targetName).trim() !== '';
  }
  return typeof cfg.instanceId === 'string' && cfg.instanceId.trim() !== '';
}

// --- Plugin helpers -----------------------------------------------------------

function hasPluginApi() {
  return typeof Pebble !== 'undefined' &&
         typeof Pebble.enumeratePlugins === 'function' &&
         typeof Pebble.invokeAction === 'function' &&
         typeof Pebble.subscribeToSource === 'function';
}

function findGoogleHomePlugin() {
  if (!hasPluginApi()) return null;
  var plugins;
  try {
    plugins = Pebble.enumeratePlugins() || [];
  } catch (e) {
    log('enumeratePlugins threw: ' + e);
    return null;
  }
  for (var i = 0; i < plugins.length; i++) {
    if (plugins[i] && String(plugins[i].uuid || '').toLowerCase() === GOOGLE_HOME_PLUGIN_UUID) {
      return plugins[i];
    }
  }
  return null;
}

function propText(prop) {
  if (!prop) return '';
  if (prop.shortText && prop.shortText.text != null) return String(prop.shortText.text);
  if (prop.longText && prop.longText.text != null) return String(prop.longText.text);
  return '';
}

function propBool(prop) {
  if (!prop || !prop.boolean || typeof prop.boolean.value !== 'boolean') return null;
  return prop.boolean.value;
}

function propNum(prop) {
  if (!prop || !prop.numericValue || typeof prop.numericValue.value !== 'number') return null;
  return prop.numericValue.value;
}

function readSourceOnce(category, item, pluginUuid, timeoutMs) {
  return new Promise(function (resolve, reject) {
    var settled = false;
    var sub = null;
    var timer = setTimeout(function () {
      if (settled) return;
      settled = true;
      if (sub && typeof sub.unsubscribe === 'function') {
        try { sub.unsubscribe(); } catch (e) { /* ignore */ }
      }
      reject({ code: 'TIMEOUT', message: 'Reading ' + category + '/' + item + ' timed out' });
    }, timeoutMs || 6000);

    function cleanup() {
      clearTimeout(timer);
      if (sub && typeof sub.unsubscribe === 'function') {
        try { sub.unsubscribe(); } catch (e) { /* ignore */ }
      }
    }

    try {
      sub = Pebble.subscribeToSource({
        category: category,
        item: item,
        plugin: pluginUuid,
        onData: function (envelope) {
          if (settled) return;
          settled = true;
          cleanup();
          resolve(envelope || { instances: [] });
        },
        onError: function (err) {
          if (settled) return;
          settled = true;
          cleanup();
          reject(err || { code: 'UNKNOWN', message: 'Source read failed' });
        }
      });
    } catch (e) {
      if (!settled) {
        settled = true;
        cleanup();
        reject({ code: 'UNKNOWN', message: e && e.message ? e.message : String(e) });
      }
    }
  });
}

function parseDevice(instance) {
  var p = (instance && instance.properties) || {};
  var rawCaps = propText(p.capabilities);
  var caps = rawCaps
    ? rawCaps.split(',').map(function (c) { return c.trim().toLowerCase(); }).filter(Boolean)
    : [];
  return {
    instanceId: String(instance.instanceId),
    name: propText(p.name) || 'Unnamed Device',
    room: propText(p.room) || 'Unassigned',
    type: propText(p.type) || '',
    capabilities: caps,
    online: propBool(p.online),
    on: propBool(p.on),
    locked: propBool(p.locked),
    muted: propBool(p.muted),
    brightness: propNum(p.brightness),
    volume: propNum(p.volume)
  };
}

function parseAutomation(instance) {
  var p = (instance && instance.properties) || {};
  return {
    instanceId: String(instance.instanceId),
    name: propText(p.name) || 'Unnamed Automation',
    manuallyRunnable: propBool(p.manually_runnable) !== false
  };
}

function classifyError(code, rawMessage) {
  var c = String(code || 'UNKNOWN').toUpperCase();
  var msg = rawMessage ? String(rawMessage).trim() : '';

  if (c === 'PERMISSION_DENIED') {
    return {
      stage: 'PERM',
      message: 'Allow Google Home access in Pebble app'
    };
  }
  if (c === 'AUTH_REQUIRED' || /not signed in/i.test(msg)) {
    return {
      stage: 'PLUGIN',
      message: 'Sign in to Google Home plugin'
    };
  }
  if (/no unlock pin/i.test(msg)) {
    return {
      stage: 'PLUGIN',
      message: 'Set lock PIN in Google Home plugin'
    };
  }
  if (c === 'TIMEOUT') {
    return {
      stage: 'TIMEOUT',
      message: msg || 'Google Home timed out'
    };
  }
  if (c === 'RATE_LIMITED') {
    return {
      stage: 'API',
      message: 'Google Home rate limited, retry soon'
    };
  }
  if (c === 'PLUGIN_UNAVAILABLE') {
    if (/not installed|unavailable/i.test(msg) && !/failed|performed no operations|did not start/i.test(msg)) {
      return {
        stage: 'PLUGIN',
        message: msg || 'Google Home plugin unavailable'
      };
    }
    return {
      stage: 'API',
      message: msg || 'Google Home action failed'
    };
  }
  if (c === 'INVALID_ARGS' || c === 'INVALID_REQUEST') {
    return {
      stage: 'API',
      message: msg || 'Invalid action arguments'
    };
  }
  return {
    stage: 'API',
    message: msg || ('Error: ' + c)
  };
}

// --- Core execution flow ------------------------------------------------------

function resolveDirectCall(cfg) {
  var args = cfg.args || {};
  switch (cfg.action) {
    case 'turn_on':
      return { action: 'turn_on', args: { id: cfg.instanceId }, successText: 'Turned ON' };
    case 'turn_off':
      return { action: 'turn_off', args: { id: cfg.instanceId }, successText: 'Turned OFF' };
    case 'lock':
      return { action: 'lock', args: { id: cfg.instanceId }, successText: 'Locked' };
    case 'unlock':
      return { action: 'unlock', args: { id: cfg.instanceId }, successText: 'Unlocked' };
    case 'activate_scene':
      return { action: 'activate_scene', args: { id: cfg.instanceId }, successText: 'Scene activated' };
    case 'set_muted': {
      var muted = args.muted !== false;
      return { action: 'set_muted', args: { id: cfg.instanceId, muted: muted }, successText: muted ? 'Muted' : 'Unmuted' };
    }
    case 'set_brightness': {
      var pct = parseInt(args.brightness_pct, 10);
      if (isNaN(pct)) pct = 100;
      if (pct < 0) pct = 0;
      if (pct > 100) pct = 100;
      return { action: 'set_brightness', args: { id: cfg.instanceId, brightness_pct: pct }, successText: 'Brightness ' + pct + '%' };
    }
    case 'media_control': {
      var cmd = String(args.command || 'pause').toLowerCase();
      if (cmd !== 'play' && cmd !== 'pause' && cmd !== 'stop') cmd = 'pause';
      var label = cmd === 'play' ? 'Playing' : cmd === 'stop' ? 'Stopped' : 'Paused';
      return { action: 'media_control', args: { id: cfg.instanceId, command: cmd }, successText: label };
    }
    case 'run_automation': {
      var name = String(cfg.automationName || cfg.targetName || '').trim();
      return { action: 'run_automation', args: { name: name }, successText: 'Automation started' };
    }
    default:
      return null;
  }
}

function resolveToggleCall(cfg, pluginId) {
  return readSourceOnce('home', 'device', pluginId, 6000).then(function (envelope) {
    var list = (envelope && envelope.instances) || [];
    var match = null;
    for (var i = 0; i < list.length; i++) {
      if (String(list[i].instanceId) === String(cfg.instanceId)) {
        match = parseDevice(list[i]);
        break;
      }
    }
    if (!match) {
      throw { stage: 'API', message: 'Device not found in Google Home' };
    }

    if (cfg.action === 'toggle_power') {
      var turnOff = match.on === true;
      return {
        action: turnOff ? 'turn_off' : 'turn_on',
        args: { id: cfg.instanceId },
        successText: turnOff ? 'Turned OFF' : 'Turned ON'
      };
    }
    if (cfg.action === 'toggle_lock') {
      var doUnlock = match.locked === true;
      return {
        action: doUnlock ? 'unlock' : 'lock',
        args: { id: cfg.instanceId },
        successText: doUnlock ? 'Unlocked' : 'Locked'
      };
    }
    if (cfg.action === 'toggle_mute') {
      var nextMute = match.muted !== true;
      return {
        action: 'set_muted',
        args: { id: cfg.instanceId, muted: nextMute },
        successText: nextMute ? 'Muted' : 'Unmuted'
      };
    }
    throw { stage: 'CONFIG', message: 'Unsupported toggle action' };
  }, function (err) {
    throw classifyError(err && err.code, err && err.message);
  });
}

function executeAction(cfg, onProgress) {
  if (!isValidConfig(cfg)) {
    return Promise.resolve({
      ok: false,
      stage: 'CONFIG',
      message: 'Config: Open phone settings'
    });
  }

  if (!hasPluginApi()) {
    return Promise.resolve({
      ok: false,
      stage: 'PLUGIN',
      message: 'Plugin API unavailable (update Pebble app)'
    });
  }

  var plugin = findGoogleHomePlugin();
  if (!plugin) {
    return Promise.resolve({
      ok: false,
      stage: 'PLUGIN',
      message: 'Install Google Home plugin in Pebble app'
    });
  }

  var pluginId = cfg.pluginId || plugin.uuid || GOOGLE_HOME_PLUGIN_UUID;
  var isToggle = cfg.action === 'toggle_power' || cfg.action === 'toggle_lock' || cfg.action === 'toggle_mute';

  var callPromise;
  if (isToggle) {
    if (onProgress) onProgress('Reading state...');
    callPromise = resolveToggleCall(cfg, pluginId);
  } else {
    var direct = resolveDirectCall(cfg);
    if (!direct) {
      return Promise.resolve({
        ok: false,
        stage: 'CONFIG',
        message: 'Unknown action: ' + cfg.action
      });
    }
    callPromise = Promise.resolve(direct);
  }

  return callPromise.then(function (call) {
    if (onProgress) onProgress('Calling Google Home...');
    log('invokeAction ' + call.action + ' ' + JSON.stringify(call.args));
    return Pebble.invokeAction({
      plugin: pluginId,
      action: call.action,
      args: call.args,
      timeoutMs: 11000
    }).then(function (result) {
      if (result && result.ok === true) {
        return {
          ok: true,
          message: call.successText || result.text || 'Done'
        };
      }
      var classified = classifyError(result && result.code, result && result.message);
      return {
        ok: false,
        stage: classified.stage,
        message: classified.message
      };
    }, function (err) {
      var classified = classifyError(err && err.code, err && err.message ? err.message : String(err));
      return {
        ok: false,
        stage: classified.stage,
        message: classified.message
      };
    });
  }, function (err) {
    if (err && err.stage && err.message) {
      return { ok: false, stage: err.stage, message: err.message };
    }
    var classified = classifyError(err && err.code, err && err.message ? err.message : String(err));
    return {
      ok: false,
      stage: classified.stage,
      message: classified.message
    };
  });
}

// --- Watch lifecycle & AppMessage handlers ------------------------------------

var isExecuting = false;

Pebble.addEventListener('ready', function () {
  var cfg = loadConfig();
  var prefs = loadPrefs();
  log('ready; configured=' + isValidConfig(cfg) + '; menuAutoRun=' + prefs.menuAutoRun);
  syncSettingsToWatch(STATUS.JS_READY);
});

Pebble.addEventListener('appmessage', function (e) {
  var payload = (e && e.payload) || {};
  if (payload.KEY_CMD !== CMD.EXECUTE) return;

  if (isExecuting) {
    log('Ignoring duplicate CMD_EXECUTE while execution in flight');
    return;
  }
  isExecuting = true;

  var cfg = loadConfig();
  var targetName = cfg && cfg.targetName ? cfg.targetName : '';

  executeAction(cfg, function (progressMessage) {
    sendStatus(STATUS.DISPATCHING, '', progressMessage, targetName);
  }).then(function (outcome) {
    isExecuting = false;
    if (outcome.ok) {
      log('Execution succeeded: ' + outcome.message);
      sendStatus(STATUS.SUCCESS, '', outcome.message, targetName);
    } else {
      log('Execution failed [' + outcome.stage + ']: ' + outcome.message);
      sendStatus(STATUS.ERROR, outcome.stage, outcome.message, targetName);
    }
  }, function (err) {
    isExecuting = false;
    var msg = err && err.message ? err.message : String(err);
    log('Unexpected execution error: ' + msg);
    sendStatus(STATUS.ERROR, 'API', msg, targetName);
  });
});

// --- Native v2 Settings Page Bridge (`config.html`) ---------------------------

function discoverTargets() {
  if (!hasPluginApi()) {
    return Promise.resolve({
      pluginApiAvailable: false,
      pluginInstalled: false,
      pluginName: '',
      devices: [],
      automations: [],
      error: 'Plugin API is not available in this Pebble app version. Please update to Pebble app v2.0.0+.'
    });
  }

  var plugin = findGoogleHomePlugin();
  if (!plugin) {
    return Promise.resolve({
      pluginApiAvailable: true,
      pluginInstalled: false,
      pluginName: '',
      devices: [],
      automations: [],
      error: 'The official Google Home plugin is not installed. Install and sign in to it from the Plugins tab in the Pebble app.'
    });
  }

  var devicesPromise = readSourceOnce('home', 'device', plugin.uuid, 10000)
    .then(function (env) {
      var list = ((env && env.instances) || []).map(parseDevice);
      list.sort(function (a, b) {
        return a.room.localeCompare(b.room) || a.name.localeCompare(b.name);
      });
      return { ok: true, items: list };
    }, function (err) {
      return { ok: false, error: classifyError(err && err.code, err && err.message) };
    });

  var automationsPromise = readSourceOnce('home', 'automation', plugin.uuid, 10000)
    .then(function (env) {
      var list = ((env && env.instances) || []).map(parseAutomation).filter(function (a) {
        return a.manuallyRunnable;
      });
      list.sort(function (a, b) { return a.name.localeCompare(b.name); });
      return { ok: true, items: list };
    }, function () {
      // Automations are optional; do not fail device loading if automations call fails
      return { ok: true, items: [] };
    });

  return Promise.all([devicesPromise, automationsPromise]).then(function (results) {
    var devRes = results[0];
    var autoRes = results[1];
    return {
      pluginApiAvailable: true,
      pluginInstalled: true,
      pluginUuid: plugin.uuid,
      pluginName: plugin.name || 'Google Home',
      devices: devRes.ok ? devRes.items : [],
      automations: autoRes.ok ? autoRes.items : [],
      error: devRes.ok ? '' : devRes.error.message,
      errorStage: devRes.ok ? '' : devRes.error.stage
    };
  });
}

Pebble.addEventListener('configmessage', function (e) {
  var msg = (e && e.data) || {};

  if (msg.type === 'init' || msg.type === 'refresh') {
    discoverTargets().then(function (state) {
      state.config = loadConfig();
      state.prefs = loadPrefs();
      e.respond(state);
    }, function (err) {
      e.respond({
        pluginApiAvailable: hasPluginApi(),
        pluginInstalled: false,
        devices: [],
        automations: [],
        config: loadConfig(),
        prefs: loadPrefs(),
        error: err && err.message ? err.message : String(err)
      });
    });
    return;
  }

  if (msg.type === 'set_prefs') {
    var updatedPrefs = savePrefs(msg.prefs || {});
    log('Saved prefs: menuAutoRun=' + updatedPrefs.menuAutoRun + ', colorBacklight=' + updatedPrefs.colorBacklight);
    syncSettingsToWatch(STATUS.CONFIG_SYNC);
    e.respond({ ok: true, prefs: updatedPrefs });
    return;
  }

  if (msg.type === 'save') {
    var next = msg.config || {};
    var normalized = {
      pluginId: GOOGLE_HOME_PLUGIN_UUID,
      targetType: next.targetType === 'automation' ? 'automation' : 'device',
      instanceId: String(next.instanceId || ''),
      targetName: clipUtf8(next.targetName || next.automationName || 'Google Home', MAX_TARGET_NAME_BYTES),
      automationName: next.targetType === 'automation' ? String(next.automationName || next.targetName || '') : '',
      room: String(next.room || ''),
      deviceType: String(next.deviceType || ''),
      action: String(next.action || ''),
      args: (next.args && typeof next.args === 'object') ? next.args : {}
    };

    if (!isValidConfig(normalized)) {
      e.respond({ ok: false, error: 'Please choose a target and an action.' });
      return;
    }

    saveConfig(normalized);
    var savedPrefs = msg.prefs ? savePrefs(msg.prefs) : loadPrefs();
    log('Saved config: ' + normalized.targetName + ' -> ' + normalized.action + ' (menuAutoRun=' + savedPrefs.menuAutoRun + ')');

    // Sync cached target name, action label, and menu auto-run flag to the watch
    syncSettingsToWatch(STATUS.CONFIG_SYNC);
    e.respond({ ok: true, config: normalized, prefs: savedPrefs });
    return;
  }

  if (msg.type === 'test') {
    var testCfg = msg.config || loadConfig();
    executeAction(testCfg, null).then(function (outcome) {
      e.respond(outcome);
    }, function (err) {
      e.respond({ ok: false, stage: 'API', message: err && err.message ? err.message : String(err) });
    });
    return;
  }

  if (msg.type === 'clear') {
    clearConfig();
    syncSettingsToWatch(STATUS.CONFIG_SYNC);
    e.respond({ ok: true, prefs: loadPrefs() });
    return;
  }

  e.respond({ ok: false, error: 'Unknown config message type' });
});
