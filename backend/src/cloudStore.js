const fs = require('fs');
const path = require('path');

/**
 * Dual-Cloud Store:
 * - Primary: Firebase (RTDB + Storage + FCM) when configured, or local primary mirror in dev/staging.
 * - Backup: Supabase (PostgreSQL + private Storage) when configured, or independent local backup mirror in dev/staging.
 *
 * Supports:
 * - Independent failover: if Firebase fails or is simulated down, writes/reads seamlessly use Supabase.
 * - Idempotent event image & metadata upserts by event_id.
 * - Merging & deduplicating history from BOTH clouds, preferring records with complete metadata & committed image.
 */
class DualCloudStore {
  constructor(options = {}) {
    this.dataDir = options.dataDir || path.join(__dirname, '..', 'data');
    this.fbDir = path.join(this.dataDir, 'firebase_store');
    this.sbDir = path.join(this.dataDir, 'supabase_store');
    fs.mkdirSync(path.join(this.fbDir, 'images'), { recursive: true });
    fs.mkdirSync(path.join(this.sbDir, 'images'), { recursive: true });

    this.simulatedOutage = {
      firebase: false,
      supabase: false,
    };

    this.firebaseAdmin = null;
    this.firebaseDb = null;
    this.firebaseBucket = null;
    this.supabase = null;
    this.supabaseBucket = process.env.SUPABASE_STORAGE_BUCKET || 'door-images';

    this._initRealProviders();
    this._seedInitialData();
  }

  _initRealProviders() {
    // 1. Optional real Firebase Admin SDK (supports file path OR JSON env var for Render)
    const saPath = process.env.FIREBASE_SERVICE_ACCOUNT_PATH;
    const saJson = process.env.FIREBASE_SERVICE_ACCOUNT_JSON;
    if (saJson || (saPath && fs.existsSync(saPath))) {
      try {
        const admin = require('firebase-admin');
        const serviceAccount = saJson
          ? JSON.parse(saJson)
          : JSON.parse(fs.readFileSync(saPath, 'utf8'));
        if (!admin.apps.length) {
          admin.initializeApp({
            credential: admin.credential.cert(serviceAccount),
            databaseURL: process.env.FIREBASE_DATABASE_URL,
            storageBucket: process.env.FIREBASE_STORAGE_BUCKET || undefined,
          });
        }
        this.firebaseAdmin = admin;
        this.firebaseDb = admin.database();
        this.firebaseBucket = process.env.FIREBASE_STORAGE_BUCKET
          ? admin.storage().bucket()
          : null;
      } catch (err) {
        console.warn('[Firebase] Falling back to local mirror:', err.message);
      }
    }

    // 2. Optional real Supabase client
    if (process.env.SUPABASE_URL && process.env.SUPABASE_SERVICE_ROLE_KEY) {
      try {
        const { createClient } = require('@supabase/supabase-js');
        this.supabaseUrl = process.env.SUPABASE_URL;
        this.supabase = createClient(
          process.env.SUPABASE_URL,
          process.env.SUPABASE_SERVICE_ROLE_KEY,
          { auth: { persistSession: false } }
        );
      } catch (err) {
        console.warn('[Supabase] Falling back to local mirror:', err.message);
      }
    }
  }

  _readJson(filePath, fallback) {
    try {
      if (!fs.existsSync(filePath)) return fallback;
      return JSON.parse(fs.readFileSync(filePath, 'utf8'));
    } catch {
      return fallback;
    }
  }

  _writeJson(filePath, data) {
    fs.writeFileSync(filePath, JSON.stringify(data, null, 2), 'utf8');
  }

  _seedInitialData() {
    const fbEventsPath = path.join(this.fbDir, 'events.json');
    const sbEventsPath = path.join(this.sbDir, 'events.json');
    const deviceId = process.env.DEVICE_ID || 'esp32-door-01';

    if (!fs.existsSync(fbEventsPath)) {
      const now = Date.now();
      const sampleJpeg = Buffer.from(
        '/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwgJC4nICIsIxwcKDcpLDAxNDQ0Hyc5PTgyPC4zNDL/wAALCAABAAEBAREA/8QAFAABAAAAAAAAAAAAAAAAAAAACf/EABQQAQAAAAAAAAAAAAAAAAAAAAD/2gAIAQEAAD8AVN//2Q==',
        'base64'
      );

      // Seed 2 events in Firebase (primary)
      const fbEvents = {
        'evt-20261205-001': {
          event_id: 'evt-20261205-001',
          device_id: deviceId,
          boot_id: 'boot-101',
          event_type: 'DOOR_OPEN',
          door_open: true,
          armed: true,
          buzzer_triggered: true,
          timestamp: now - 15 * 60 * 1000,
          time_valid: true,
          image_status: 'committed',
          object_path: 'events/evt-20261205-001.jpg',
          image_committed: true,
          notify_intent: true,
          provider: 'firebase',
        },
        'evt-20261205-002': {
          event_id: 'evt-20261205-002',
          device_id: deviceId,
          boot_id: 'boot-101',
          event_type: 'DOOR_OPEN',
          door_open: true,
          armed: false,
          buzzer_triggered: false,
          timestamp: now - 2 * 60 * 60 * 1000,
          time_valid: true,
          image_status: 'metadata_only',
          object_path: null,
          image_committed: false,
          notify_intent: false,
          provider: 'firebase',
        },
      };
      this._writeJson(fbEventsPath, fbEvents);
      fs.writeFileSync(path.join(this.fbDir, 'images', 'evt-20261205-001.jpg'), sampleJpeg);
    }

    if (!fs.existsSync(sbEventsPath)) {
      const now = Date.now();
      // Seed 1 failover event stored only in Supabase (demonstrates dual-cloud merge!)
      // plus 1 duplicate event_id to demonstrate deduplication.
      const sbEvents = {
        'evt-20261204-099': {
          event_id: 'evt-20261204-099',
          device_id: deviceId,
          boot_id: 'boot-100',
          event_type: 'DOOR_OPEN',
          door_open: true,
          armed: true,
          buzzer_triggered: true,
          timestamp: null, // Demonstrates time_valid = false rule
          time_valid: false,
          image_status: 'metadata_only',
          object_path: null,
          image_committed: false,
          notify_intent: true,
          provider: 'supabase',
          created_at: now - 26 * 60 * 60 * 1000,
        },
      };
      this._writeJson(sbEventsPath, sbEvents);
    }
  }

  getCloudHealth() {
    return {
      firebase: {
        mode: this.firebaseDb ? 'live' : 'local-staging',
        healthy: !this.simulatedOutage.firebase,
      },
      supabase: {
        mode: this.supabase ? 'live' : 'local-staging',
        healthy: !this.simulatedOutage.supabase,
      },
    };
  }

  async putEventImage(eventId, jpegBuffer) {
    const objectPath = `events/${eventId}.jpg`;
    const errors = [];

    // 1. Try Firebase Storage (Primary) only when bucket is enabled (Blaze)
    if (!this.simulatedOutage.firebase && (this.firebaseBucket || !this.firebaseDb)) {
      try {
        if (this.firebaseBucket) {
          await this.firebaseBucket.file(objectPath).save(jpegBuffer, {
            contentType: 'image/jpeg',
            resumable: false,
          });
        }
        fs.writeFileSync(path.join(this.fbDir, 'images', `${eventId}.jpg`), jpegBuffer);
        return { event_id: eventId, provider: 'firebase', committed: true, object_path: objectPath };
      } catch (err) {
        errors.push(`firebase:${err.message}`);
      }
    } else {
      errors.push('firebase:simulated_outage');
    }

    // 2. Failover to Supabase (Backup)
    if (!this.simulatedOutage.supabase) {
      try {
        if (this.supabase) {
          const { error } = await this.supabase.storage
            .from(this.supabaseBucket)
            .upload(objectPath, jpegBuffer, { contentType: 'image/jpeg', upsert: true });
          if (error) throw error;
        }
        fs.writeFileSync(path.join(this.sbDir, 'images', `${eventId}.jpg`), jpegBuffer);
        return { event_id: eventId, provider: 'supabase', committed: true, object_path: objectPath };
      } catch (err) {
        errors.push(`supabase:${err.message}`);
      }
    } else {
      errors.push('supabase:simulated_outage');
    }

    const err = new Error(`Both clouds unavailable for image upload (${errors.join(', ')})`);
    err.statusCode = 503;
    throw err;
  }

  async hasImage(eventId, provider) {
    const dir = provider === 'supabase' ? this.sbDir : this.fbDir;
    return fs.existsSync(path.join(dir, 'images', `${eventId}.jpg`));
  }

  async getEventImage(eventId) {
    // Check Firebase first if healthy
    if (!this.simulatedOutage.firebase) {
      const fbPath = path.join(this.fbDir, 'images', `${eventId}.jpg`);
      if (fs.existsSync(fbPath)) {
        return { buffer: fs.readFileSync(fbPath), provider: 'firebase' };
      }
    }
    // Check Supabase backup (local disk, then live Supabase Storage)
    if (!this.simulatedOutage.supabase) {
      const sbPath = path.join(this.sbDir, 'images', `${eventId}.jpg`);
      if (fs.existsSync(sbPath)) {
        return { buffer: fs.readFileSync(sbPath), provider: 'supabase' };
      }
      if (this.supabase) {
        try {
          const { data, error } = await this.supabase.storage
            .from(this.supabaseBucket)
            .download(`events/${eventId}.jpg`);
          if (!error && data) {
            const ab = await data.arrayBuffer();
            const buffer = Buffer.from(ab);
            if (buffer.length > 0) {
              return { buffer, provider: 'supabase' };
            }
          }
        } catch (_err) {
          // ignore and return null
        }
      }
    }
    return null;
  }

  async putEventMetadata(eventId, payload) {
    const errors = [];
    const timeValid = payload.time_valid === true;
    const baseRecord = {
      event_id: eventId,
      device_id: payload.device_id,
      boot_id: payload.boot_id || 'unknown',
      event_type: payload.event_type || 'DOOR_OPEN',
      door_open: payload.door_open !== false,
      armed: payload.armed === true,
      buzzer_triggered: payload.buzzer_triggered === true,
      // Strict rule: never replace missing UTC with upload time
      timestamp: timeValid && typeof payload.timestamp === 'number' ? payload.timestamp : null,
      time_valid: timeValid,
      image_status: payload.image_status || 'none',
      object_path: payload.object_path || null,
      notify_intent: payload.notify_intent === true,
      created_at: Date.now(),
    };

    // 1. Try Firebase Realtime Database (Primary - free Spark plan)
    if (!this.simulatedOutage.firebase) {
      try {
        const imageCommitted =
          (await this.hasImage(eventId, 'firebase')) ||
          (await this.hasImage(eventId, 'supabase'));
        const record = {
          ...baseRecord,
          image_committed: imageCommitted,
          object_path: imageCommitted ? `events/${eventId}.jpg` : baseRecord.object_path,
          image_status: imageCommitted ? 'committed' : baseRecord.image_status,
          provider: 'firebase',
        };
        if (this.firebaseDb) {
          await Promise.race([
            this.firebaseDb.ref(`events/${eventId}`).set(record),
            new Promise((_, reject) =>
              setTimeout(() => reject(new Error('firebase_rtdb_timeout')), 5000)
            ),
          ]);
        }
        const fbPath = path.join(this.fbDir, 'events.json');
        const all = this._readJson(fbPath, {});
        all[eventId] = record;
        this._writeJson(fbPath, all);
        return {
          event_id: eventId,
          provider: 'firebase',
          committed: true,
          image_committed: imageCommitted,
          record,
        };
      } catch (err) {
        errors.push(`firebase:${err.message}`);
      }
    } else {
      errors.push('firebase:simulated_outage');
    }

    // 2. Failover to Supabase (Backup)
    if (!this.simulatedOutage.supabase) {
      try {
        const imageCommitted = await this.hasImage(eventId, 'supabase');
        const record = {
          ...baseRecord,
          image_committed: imageCommitted,
          object_path: imageCommitted ? `events/${eventId}.jpg` : baseRecord.object_path,
          image_status: imageCommitted ? 'committed' : baseRecord.image_status,
          provider: 'supabase',
        };
        if (this.supabase) {
          await this.supabase
            .from('devices')
            .upsert({ device_id: record.device_id, owner_email: process.env.DEMO_USER_EMAIL || 'admin@snapdoor.local' }, { onConflict: 'device_id' });
          const { created_at, ...sbRow } = record;
          const { error } = await this.supabase.from('events').upsert(sbRow, { onConflict: 'event_id' });
          if (error) throw error;
        }
        const sbPath = path.join(this.sbDir, 'events.json');
        const all = this._readJson(sbPath, {});
        all[eventId] = record;
        this._writeJson(sbPath, all);
        return {
          event_id: eventId,
          provider: 'supabase',
          committed: true,
          image_committed: imageCommitted,
          record,
        };
      } catch (err) {
        errors.push(`supabase:${err.message}`);
      }
    } else {
      errors.push('supabase:simulated_outage');
    }

    const err = new Error(`Both clouds unavailable for event metadata (${errors.join(', ')})`);
    err.statusCode = 503;
    throw err;
  }

  /**
   * Read from BOTH Firebase and Supabase, merge & deduplicate by event_id.
   * Prefers the record with image_committed=true and richer metadata.
   */
  async listMergedEvents(deviceId) {
    const sourcesStatus = {
      firebase: 'ok',
      supabase: 'ok',
    };
    const merged = new Map();

    const absorb = (event) => {
      if (!event || (deviceId && event.device_id !== deviceId)) return;
      const existing = merged.get(event.event_id);
      if (!existing) {
        merged.set(event.event_id, event);
        return;
      }
      // Prefer record with committed image, then time_valid, then firebase
      const existingScore = (existing.image_committed ? 4 : 0) + (existing.time_valid ? 2 : 0) + (existing.provider === 'firebase' ? 1 : 0);
      const nextScore = (event.image_committed ? 4 : 0) + (event.time_valid ? 2 : 0) + (event.provider === 'firebase' ? 1 : 0);
      if (nextScore > existingScore) {
        merged.set(event.event_id, event);
      }
    };

    // Read Firebase (live RTDB events first, then local staging fallback)
    if (!this.simulatedOutage.firebase) {
      try {
        let hasLiveFb = false;
        if (this.firebaseDb) {
          const snap = await this.firebaseDb.ref('events').limitToLast(50).once('value');
          const raw = snap.val();
          if (raw && typeof raw === 'object') {
            hasLiveFb = true;
            for (const r of Object.values(raw)) {
              if (!r || !r.event_id) continue;
              const ts = r.timestamp
                ? Date.parse(r.timestamp)
                : r.received_at
                ? Date.parse(r.received_at)
                : Date.now();
              absorb({
                event_id: r.event_id,
                device_id: r.device_id,
                boot_id: String(r.boot_id || ''),
                event_type: r.event_type || 'DOOR_OPEN',
                door_open: r.door_status !== 'CLOSED',
                armed: Boolean(r.armed),
                buzzer_triggered: Boolean(r.buzzer || (r.raw_payload && r.raw_payload.buzzer_requested)),
                timestamp: Number.isFinite(ts) ? ts : Date.now(),
                time_valid: Boolean(r.time_valid || r.received_at),
                image_status: r.image_status === 'OK' ? 'committed' : 'error',
                object_path: r.image_path || `events/${r.event_id}.jpg`,
                image_committed: r.image_status === 'OK',
                notify_intent: true,
                provider: 'firebase',
              });
            }
          }
        }
        if (!hasLiveFb) {
          const fbEvents = this._readJson(path.join(this.fbDir, 'events.json'), {});
          Object.values(fbEvents).forEach(absorb);
        }
      } catch {
        sourcesStatus.firebase = 'error';
      }
    } else {
      sourcesStatus.firebase = 'unavailable';
    }

    // Read Supabase (live snapdoor_events table first, then local staging fallback)
    if (!this.simulatedOutage.supabase) {
      try {
        let hasLiveRows = false;
        if (this.supabase) {
          const { data: rows } = await this.supabase
            .from('snapdoor_events')
            .select('*')
            .order('created_at', { ascending: false })
            .limit(50);
          if (Array.isArray(rows) && rows.length > 0) {
            hasLiveRows = true;
            for (const r of rows) {
              const ts = r.event_timestamp
                ? Date.parse(r.event_timestamp)
                : r.created_at
                ? Date.parse(r.created_at)
                : Date.now();
              const objPath = r.image_path || `events/${r.event_id}.jpg`;
              const pubUrl = this.supabaseUrl
                ? `${this.supabaseUrl.replace(/\/+$/, '')}/storage/v1/object/public/${this.supabaseBucket}/${objPath}`
                : null;
              absorb({
                event_id: r.event_id,
                device_id: r.device_id,
                boot_id: String(r.boot_id || ''),
                event_type: r.event_type || 'DOOR_OPEN',
                door_open: r.door_status !== 'CLOSED',
                armed: Boolean(r.armed),
                buzzer_triggered: Boolean(r.buzzer || (r.raw_payload && r.raw_payload.buzzer_requested)),
                timestamp: Number.isFinite(ts) ? ts : Date.now(),
                time_valid: Boolean(r.time_valid || r.created_at),
                image_status: r.image_status === 'OK' ? 'committed' : 'error',
                object_path: objPath,
                image_url: pubUrl,
                image_committed: r.image_status === 'OK',
                notify_intent: true,
                provider: 'supabase',
              });
            }
          }
        }
        if (!hasLiveRows) {
          const sbEvents = this._readJson(path.join(this.sbDir, 'events.json'), {});
          Object.values(sbEvents).forEach(absorb);
        }
      } catch {
        sourcesStatus.supabase = 'error';
      }
    } else {
      sourcesStatus.supabase = 'unavailable';
    }

    const items = Array.from(merged.values()).sort((a, b) => {
      const ta = a.timestamp ?? a.created_at ?? 0;
      const tb = b.timestamp ?? b.created_at ?? 0;
      return tb - ta;
    });

    return { items, sourcesStatus };
  }
}

module.exports = { DualCloudStore };
