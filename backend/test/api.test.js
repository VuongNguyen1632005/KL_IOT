const test = require('node:test');
const assert = require('node:assert/strict');
const http = require('node:http');
const os = require('node:os');
const path = require('node:path');
const fs = require('node:fs');
const { createApp } = require('../src/app');

async function startTestServer() {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'snapdoor-test-'));
  const app = createApp({ dataDir: tmpDir });
  const server = http.createServer(app);
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const { port } = server.address();
  return {
    baseUrl: `http://127.0.0.1:${port}`,
    close: () =>
      new Promise((resolve) => {
        server.close(() => {
          fs.rmSync(tmpDir, { recursive: true, force: true });
          resolve();
        });
      }),
  };
}

test('SnapDoor Dual-Cloud REST API: auth, failover, merge, config, commands', async () => {
  const { baseUrl, close } = await startTestServer();
  try {
    // 1. Login
    const loginRes = await fetch(`${baseUrl}/api/auth/login`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ email: 'admin@snapdoor.local', password: 'snapdoor123' }),
    });
    assert.equal(loginRes.status, 200);
    const { token } = await loginRes.json();
    assert.ok(token);

    // 2. ESP32 uploads JPEG + metadata to Firebase (primary)
    const fakeJpeg = Buffer.from([0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0xff, 0xd9]);
    const imgRes = await fetch(`${baseUrl}/api/events/evt-test-fb-1/image`, {
      method: 'PUT',
      headers: { 'X-Device-Token': 'esp32-staging-token-01', 'Content-Type': 'image/jpeg' },
      body: fakeJpeg,
    });
    assert.equal(imgRes.status, 200);
    const imgAck = await imgRes.json();
    assert.equal(imgAck.provider, 'firebase');
    assert.equal(imgAck.committed, true);

    const metaRes = await fetch(`${baseUrl}/api/events/evt-test-fb-1`, {
      method: 'PUT',
      headers: { 'X-Device-Token': 'esp32-staging-token-01', 'Content-Type': 'application/json' },
      body: JSON.stringify({
        device_id: 'esp32-door-01',
        event_type: 'DOOR_OPEN',
        armed: true,
        buzzer_triggered: true,
        timestamp: Date.now(),
        time_valid: true,
        notify_intent: true,
      }),
    });
    assert.equal(metaRes.status, 200);
    const metaAck = await metaRes.json();
    assert.equal(metaAck.provider, 'firebase');
    assert.equal(metaAck.image_committed, true);

    // 3. Simulate Firebase outage -> ESP32 fails over to Supabase backup!
    await fetch(`${baseUrl}/api/dev/simulate-outage`, {
      method: 'POST',
      headers: { Authorization: `Bearer ${token}`, 'Content-Type': 'application/json' },
      body: JSON.stringify({ firebase: true }),
    });

    const sbMetaRes = await fetch(`${baseUrl}/api/events/evt-test-sb-1`, {
      method: 'PUT',
      headers: { 'X-Device-Token': 'esp32-staging-token-01', 'Content-Type': 'application/json' },
      body: JSON.stringify({
        device_id: 'esp32-door-01',
        event_type: 'DOOR_OPEN',
        armed: true,
        buzzer_triggered: true,
        timestamp: 999999,
        time_valid: false, // Must force timestamp to null
        notify_intent: true,
      }),
    });
    assert.equal(sbMetaRes.status, 200);
    const sbMetaAck = await sbMetaRes.json();
    assert.equal(sbMetaAck.provider, 'supabase');

    // 4. Restore Firebase & verify merged history contains both Firebase & Supabase events
    await fetch(`${baseUrl}/api/dev/simulate-outage`, {
      method: 'POST',
      headers: { Authorization: `Bearer ${token}`, 'Content-Type': 'application/json' },
      body: JSON.stringify({ firebase: false }),
    });

    const listRes = await fetch(`${baseUrl}/api/app/devices/esp32-door-01/events?range=all`, {
      headers: { Authorization: `Bearer ${token}` },
    });
    assert.equal(listRes.status, 200);
    const listData = await listRes.json();
    const fbItem = listData.items.find((e) => e.event_id === 'evt-test-fb-1');
    const sbItem = listData.items.find((e) => e.event_id === 'evt-test-sb-1');
    assert.ok(fbItem && sbItem);
    assert.equal(sbItem.timestamp, null);
    assert.equal(sbItem.time_valid, false);

    // 5. Desired config increments version, pending_config_sync=true until heartbeat confirms
    const cfgRes = await fetch(`${baseUrl}/api/app/devices/esp32-door-01/config`, {
      method: 'PUT',
      headers: { Authorization: `Bearer ${token}`, 'Content-Type': 'application/json' },
      body: JSON.stringify({ armed: false, buzzer_duration_sec: 45 }),
    });
    assert.equal(cfgRes.status, 200);
    const cfgData = await cfgRes.json();
    assert.equal(cfgData.desired_config.config_version, 2);
    assert.equal(cfgData.pending_config_sync, true);

    // 6. Remote command + idempotent ACK
    const cmdRes = await fetch(`${baseUrl}/api/app/devices/esp32-door-01/commands`, {
      method: 'POST',
      headers: { Authorization: `Bearer ${token}`, 'Content-Type': 'application/json' },
      body: JSON.stringify({ type: 'test_buzzer' }),
    });
    assert.equal(cmdRes.status, 201);
    const cmd = await cmdRes.json();

    const ackRes = await fetch(`${baseUrl}/api/commands/${cmd.command_id}/ack`, {
      method: 'POST',
      headers: { 'X-Device-Token': 'esp32-staging-token-01', 'Content-Type': 'application/json' },
      body: JSON.stringify({ status: 'locked', error_code: 'GPIO12_UNVERIFIED', message: 'GPIO12 chưa xác minh' }),
    });
    assert.equal(ackRes.status, 200);
    const ackData = await ackRes.json();
    assert.equal(ackData.command.status, 'locked');
  } finally {
    await close();
  }
});
