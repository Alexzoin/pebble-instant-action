import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';

const root = path.resolve(import.meta.dirname, '..');
const pkjsSource = fs.readFileSync(path.join(root, 'src', 'pkjs', 'index.js'), 'utf8');
const configHtml = fs.readFileSync(path.join(root, 'config.html'), 'utf8');
const pkg = JSON.parse(fs.readFileSync(path.join(root, 'package.json'), 'utf8'));
const appHeader = fs.readFileSync(path.join(root, 'src', 'c', 'app.h'), 'utf8');

const GOOGLE_HOME_UUID = 'd93ea4f2-6bb2-4f51-a766-29dbe481c170';

function createRuntime(options = {}) {
  const storage = new Map(Object.entries(options.initialStorage || {}));
  const listeners = {};
  const sentMessages = [];
  const invokedActions = [];
  let unsubscribedCount = 0;

  const Pebble = {
    addEventListener(event, cb) {
      if (!listeners[event]) listeners[event] = [];
      listeners[event].push(cb);
    },
    sendAppMessage(payload, ack, nack) {
      sentMessages.push(payload);
      if (options.failAppMessage) {
        setTimeout(() => nack && nack({ error: 'NACK' }), 0);
      } else {
        setTimeout(() => ack && ack(), 0);
      }
    },
    ...(options.noPluginApi ? {} : {
      enumeratePlugins() {
        return options.plugins !== undefined
          ? options.plugins
          : [{ uuid: GOOGLE_HOME_UUID, name: 'Google Home', sources: [], actions: [] }];
      },
      subscribeToSource(req) {
        setTimeout(() => {
          if (options.sourceError) {
            req.onError && req.onError(options.sourceError);
            return;
          }
          if (req.item === 'device') {
            req.onData && req.onData({
              pluginUuid: GOOGLE_HOME_UUID,
              instances: options.devices || []
            });
          } else if (req.item === 'automation') {
            req.onData && req.onData({
              pluginUuid: GOOGLE_HOME_UUID,
              instances: options.automations || []
            });
          }
        }, 0);
        return {
          unsubscribe() {
            unsubscribedCount++;
          }
        };
      },
      invokeAction(req) {
        invokedActions.push(JSON.parse(JSON.stringify(req)));
        if (options.invokeHandler) {
          return Promise.resolve(options.invokeHandler(req));
        }
        return Promise.resolve({ ok: true, text: 'OK' });
      }
    })
  };

  const localStorage = {
    getItem(k) { return storage.has(k) ? storage.get(k) : null; },
    setItem(k, v) { storage.set(k, String(v)); },
    removeItem(k) { storage.delete(k); }
  };

  const sandbox = {
    Pebble,
    localStorage,
    console: { log() {}, error() {} },
    setTimeout,
    clearTimeout,
    Promise
  };

  vm.runInNewContext(pkjsSource, sandbox, { filename: 'src/pkjs/index.js' });

  function emit(event, payload) {
    for (const cb of listeners[event] || []) cb(payload);
  }

  function sendConfigMessage(data) {
    return new Promise((resolve) => {
      emit('configmessage', { data, respond: resolve });
    });
  }

  return {
    emit,
    sendConfigMessage,
    sentMessages,
    invokedActions,
    storage,
    get unsubscribedCount() { return unsubscribedCount; }
  };
}

const flush = (ms = 25) => new Promise((r) => setTimeout(r, ms));

const tests = [];
function test(name, fn) {
  tests.push({ name, fn });
}

test('package.json manifest v2, emery target, minimal permissions (no Internet)', () => {
  assert.equal(pkg.author, 'Alexzoin');
  assert.equal(pkg.pebble.displayName, 'Instant Action');
  assert.equal(pkg.pebble.manifestVersion, 2);
  assert.deepEqual(pkg.pebble.targetPlatforms, [
    'aplite',
    'basalt',
    'chalk',
    'diorite',
    'emery',
    'flint',
    'gabbro'
  ]);
  assert.equal(pkg.pebble.configPage, 'config.html');
  assert.deepEqual(pkg.pebble.messageKeys, [
    'KEY_CMD',
    'KEY_STATUS',
    'KEY_ERROR_STAGE',
    'KEY_MESSAGE',
    'KEY_TARGET_NAME',
    'KEY_ACTION_LABEL',
    'KEY_MENU_AUTO_RUN',
    'KEY_COLOR_BACKLIGHT'
  ]);
  const perms = pkg.pebble.usesPermissions;
  assert.equal(perms.length, 1);
  assert.equal(perms[0].name, 'InvokeAction');
  assert.equal(perms[0].plugin, GOOGLE_HOME_UUID);
  assert.equal(perms[0].required, true);
  assert.ok(!perms.some((p) => p.name === 'Internet'), 'Must not request Internet permission');
});

test('config.html inline script parses cleanly with zero external CDN links', () => {
  assert.ok(!/https?:\/\/[^"']+\.(js|css)/i.test(configHtml), 'No external CDN scripts/styles');
  const scriptMatch = configHtml.match(/<script>([\s\S]*?)<\/script>/);
  assert.ok(scriptMatch, 'Inline script found');
  new vm.Script(scriptMatch[1], { filename: 'config.html' });
});

test('C protocol constants align with PKJS', () => {
  assert.match(appHeader, /#define CMD_EXECUTE\s+1/);
  assert.match(appHeader, /#define STATUS_JS_READY\s+1/);
  assert.match(appHeader, /#define STATUS_DISPATCHING\s+2/);
  assert.match(appHeader, /#define STATUS_SUCCESS\s+3/);
  assert.match(appHeader, /#define STATUS_ERROR\s+4/);
});

test('Unconfigured launch returns STATUS_ERROR with CONFIG stage', async () => {
  const rt = createRuntime();
  rt.emit('ready');
  await flush();
  assert.equal(rt.sentMessages[0].KEY_STATUS, 1); // JS_READY

  rt.emit('appmessage', { payload: { KEY_CMD: 1 } });
  await flush();
  const last = rt.sentMessages[rt.sentMessages.length - 1];
  assert.equal(last.KEY_STATUS, 4); // ERROR
  assert.equal(last.KEY_ERROR_STAGE, 'CONFIG');
  assert.match(last.KEY_MESSAGE, /Open phone settings/i);
});

test('Missing googlehome plugin returns STATUS_ERROR with PLUGIN stage', async () => {
  const rt = createRuntime({
    plugins: [],
    initialStorage: {
      gh_trigger_config_v1: JSON.stringify({
        targetType: 'device',
        instanceId: 'dev-1',
        targetName: 'Desk Lamp',
        action: 'turn_on'
      })
    }
  });
  rt.emit('appmessage', { payload: { KEY_CMD: 1 } });
  await flush();
  const last = rt.sentMessages[rt.sentMessages.length - 1];
  assert.equal(last.KEY_STATUS, 4);
  assert.equal(last.KEY_ERROR_STAGE, 'PLUGIN');
});

test('toggle_power reads home/device, inverts ON -> turn_off, and unsubscribes', async () => {
  const rt = createRuntime({
    initialStorage: {
      gh_trigger_config_v1: JSON.stringify({
        targetType: 'device',
        instanceId: 'light-42',
        targetName: 'Living Room Light',
        action: 'toggle_power'
      })
    },
    devices: [
      {
        instanceId: 'light-42',
        properties: {
          name: { shortText: { text: 'Living Room Light' } },
          room: { shortText: { text: 'Living Room' } },
          capabilities: { longText: { text: 'on_off, brightness' } },
          on: { boolean: { value: true } }
        }
      }
    ]
  });

  rt.emit('appmessage', { payload: { KEY_CMD: 1 } });
  await flush(40);

  assert.equal(rt.unsubscribedCount, 1);
  assert.equal(rt.invokedActions.length, 1);
  assert.equal(rt.invokedActions[0].plugin, GOOGLE_HOME_UUID);
  assert.equal(rt.invokedActions[0].action, 'turn_off');
  assert.deepEqual(rt.invokedActions[0].args, { id: 'light-42' });

  assert.equal(rt.sentMessages[0].KEY_STATUS, 2); // DISPATCHING (Reading state...)
  assert.equal(rt.sentMessages[0].KEY_MESSAGE, 'Reading state...');
  const finalMsg = rt.sentMessages[rt.sentMessages.length - 1];
  assert.equal(finalMsg.KEY_STATUS, 3); // SUCCESS
  assert.equal(finalMsg.KEY_MESSAGE, 'Turned OFF');
  assert.equal(finalMsg.KEY_TARGET_NAME, 'Living Room Light');
});

test('toggle_lock inverts locked=true -> unlock without needing local PIN', async () => {
  const rt = createRuntime({
    initialStorage: {
      gh_trigger_config_v1: JSON.stringify({
        targetType: 'device',
        instanceId: 'lock-1',
        targetName: 'Front Door',
        action: 'toggle_lock'
      })
    },
    devices: [
      {
        instanceId: 'lock-1',
        properties: {
          name: { shortText: { text: 'Front Door' } },
          capabilities: { longText: { text: 'lock' } },
          locked: { boolean: { value: true } }
        }
      }
    ]
  });

  rt.emit('appmessage', { payload: { KEY_CMD: 1 } });
  await flush(40);

  assert.equal(rt.invokedActions[0].action, 'unlock');
  assert.deepEqual(rt.invokedActions[0].args, { id: 'lock-1' });
  const finalMsg = rt.sentMessages[rt.sentMessages.length - 1];
  assert.equal(finalMsg.KEY_STATUS, 3);
  assert.equal(finalMsg.KEY_MESSAGE, 'Unlocked');
});

test('run_automation passes { name } per googlehome plugin schema', async () => {
  const rt = createRuntime({
    initialStorage: {
      gh_trigger_config_v1: JSON.stringify({
        targetType: 'automation',
        instanceId: 'auto-1',
        targetName: 'Goodnight',
        automationName: 'Goodnight',
        action: 'run_automation'
      })
    }
  });

  rt.emit('appmessage', { payload: { KEY_CMD: 1 } });
  await flush(40);

  assert.equal(rt.invokedActions[0].action, 'run_automation');
  assert.deepEqual(rt.invokedActions[0].args, { name: 'Goodnight' });
  const finalMsg = rt.sentMessages[rt.sentMessages.length - 1];
  assert.equal(finalMsg.KEY_STATUS, 3);
  assert.equal(finalMsg.KEY_MESSAGE, 'Automation started');
});

test('PERMISSION_DENIED maps to PERM error stage', async () => {
  const rt = createRuntime({
    initialStorage: {
      gh_trigger_config_v1: JSON.stringify({
        targetType: 'device',
        instanceId: 'dev-1',
        targetName: 'Lamp',
        action: 'turn_on'
      })
    },
    invokeHandler: () => ({ ok: false, code: 'PERMISSION_DENIED', message: 'Denied' })
  });

  rt.emit('appmessage', { payload: { KEY_CMD: 1 } });
  await flush(40);

  const finalMsg = rt.sentMessages[rt.sentMessages.length - 1];
  assert.equal(finalMsg.KEY_STATUS, 4);
  assert.equal(finalMsg.KEY_ERROR_STAGE, 'PERM');
});

test('Deleted device ID returns API error stage with clear message', async () => {
  const rt = createRuntime({
    initialStorage: {
      gh_trigger_config_v1: JSON.stringify({
        targetType: 'device',
        instanceId: 'deleted-id',
        targetName: 'Old Lamp',
        action: 'toggle_power'
      })
    },
    devices: []
  });

  rt.emit('appmessage', { payload: { KEY_CMD: 1 } });
  await flush(40);

  const finalMsg = rt.sentMessages[rt.sentMessages.length - 1];
  assert.equal(finalMsg.KEY_STATUS, 4);
  assert.equal(finalMsg.KEY_ERROR_STAGE, 'API');
  assert.match(finalMsg.KEY_MESSAGE, /not found/i);
});

test('Long UTF-8 error messages are safely truncated to <= 95 bytes', async () => {
  const longMsg = 'Google Home error: ' + '🔥'.repeat(40);
  const rt = createRuntime({
    initialStorage: {
      gh_trigger_config_v1: JSON.stringify({
        targetType: 'device',
        instanceId: 'dev-1',
        targetName: 'Lamp',
        action: 'turn_on'
      })
    },
    invokeHandler: () => ({ ok: false, code: 'UNKNOWN', message: longMsg })
  });

  rt.emit('appmessage', { payload: { KEY_CMD: 1 } });
  await flush(40);

  const finalMsg = rt.sentMessages[rt.sentMessages.length - 1];
  assert.equal(finalMsg.KEY_STATUS, 4);
  const byteLen = Buffer.byteLength(finalMsg.KEY_MESSAGE, 'utf8');
  assert.ok(byteLen <= 95, `Expected <= 95 UTF-8 bytes, got ${byteLen}`);
  assert.ok(finalMsg.KEY_MESSAGE.endsWith('...'));
});

test('configmessage init + save + test flow works end-to-end', async () => {
  const rt = createRuntime({
    devices: [
      {
        instanceId: 'light-1',
        properties: {
          name: { shortText: { text: 'Office Light' } },
          room: { shortText: { text: 'Office' } },
          type: { shortText: { text: 'action.devices.types.LIGHT' } },
          capabilities: { longText: { text: 'on_off, brightness' } },
          on: { boolean: { value: false } }
        }
      }
    ],
    automations: [
      {
        instanceId: 'auto-1',
        properties: {
          name: { shortText: { text: 'Leaving Home' } },
          manually_runnable: { boolean: { value: true } }
        }
      }
    ]
  });

  const initReply = await rt.sendConfigMessage({ type: 'init' });
  assert.equal(initReply.pluginInstalled, true);
  assert.equal(initReply.devices.length, 1);
  assert.equal(initReply.automations.length, 1);
  assert.equal(initReply.prefs.menuAutoRun, false);
  assert.equal(initReply.prefs.colorBacklight, true);

  const prefsReply = await rt.sendConfigMessage({
    type: 'set_prefs',
    prefs: { menuAutoRun: true, colorBacklight: false }
  });
  assert.equal(prefsReply.ok, true);
  assert.equal(prefsReply.prefs.menuAutoRun, true);
  assert.equal(prefsReply.prefs.colorBacklight, false);
  await flush();
  assert.equal(rt.sentMessages[rt.sentMessages.length - 1].KEY_MENU_AUTO_RUN, 1);
  assert.equal(rt.sentMessages[rt.sentMessages.length - 1].KEY_COLOR_BACKLIGHT, 0);

  const saveReply = await rt.sendConfigMessage({
    type: 'save',
    config: {
      targetType: 'device',
      instanceId: 'light-1',
      targetName: 'Office Light',
      action: 'toggle_power',
      args: {}
    },
    prefs: { menuAutoRun: false, colorBacklight: true }
  });
  assert.equal(saveReply.ok, true);
  assert.equal(saveReply.config.pluginId, GOOGLE_HOME_UUID);
  assert.equal(saveReply.prefs.menuAutoRun, false);
  assert.equal(saveReply.prefs.colorBacklight, true);
  await flush();
  const syncMsg = rt.sentMessages[rt.sentMessages.length - 1];
  assert.equal(syncMsg.KEY_STATUS, 5); // CONFIG_SYNC
  assert.equal(syncMsg.KEY_TARGET_NAME, 'Office Light');
  assert.equal(syncMsg.KEY_ACTION_LABEL, 'Toggle On / Off');
  assert.equal(syncMsg.KEY_MENU_AUTO_RUN, 0);
  assert.equal(syncMsg.KEY_COLOR_BACKLIGHT, 1);

  const testReply = await rt.sendConfigMessage({ type: 'test' });
  assert.equal(testReply.ok, true);
  assert.equal(testReply.message, 'Turned ON');

  const clearReply = await rt.sendConfigMessage({ type: 'clear' });
  assert.equal(clearReply.ok, true);
  await flush();
  const clearSync = rt.sentMessages[rt.sentMessages.length - 1];
  assert.equal(clearSync.KEY_STATUS, 5);
  assert.equal(clearSync.KEY_TARGET_NAME, '');
  assert.equal(clearSync.KEY_ACTION_LABEL, '');
});

let passed = 0;
for (const t of tests) {
  try {
    await t.fn();
    console.log(`PASS: ${t.name}`);
    passed++;
  } catch (err) {
    console.error(`FAIL: ${t.name}`);
    console.error(err);
    process.exitCode = 1;
  }
}
console.log(`\n${passed}/${tests.length} tests passed.`);
