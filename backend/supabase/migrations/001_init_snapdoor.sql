-- SnapDoor IoT - Supabase Backup Schema (PostgreSQL + RLS)
-- Run this migration in Supabase SQL Editor after creating your staging project.

CREATE TABLE IF NOT EXISTS public.devices (
  device_id TEXT PRIMARY KEY,
  owner_email TEXT NOT NULL,
  name TEXT NOT NULL DEFAULT 'Cửa chính',
  last_seen TIMESTAMPTZ,
  door_open BOOLEAN DEFAULT FALSE,
  armed_applied BOOLEAN DEFAULT TRUE,
  applied_config_version INTEGER DEFAULT 1,
  buzzer_active BOOLEAN DEFAULT FALSE,
  pending_count INTEGER DEFAULT 0,
  health JSONB DEFAULT '{}'::jsonb,
  updated_at TIMESTAMPTZ DEFAULT NOW()
);

CREATE TABLE IF NOT EXISTS public.device_configs (
  device_id TEXT PRIMARY KEY REFERENCES public.devices(device_id) ON DELETE CASCADE,
  config_version INTEGER NOT NULL DEFAULT 1,
  armed BOOLEAN NOT NULL DEFAULT TRUE,
  buzzer_enabled BOOLEAN NOT NULL DEFAULT TRUE,
  buzzer_duration_sec INTEGER NOT NULL DEFAULT 30 CHECK (buzzer_duration_sec BETWEEN 1 AND 60),
  capture_on_open BOOLEAN NOT NULL DEFAULT TRUE,
  notify_enabled BOOLEAN NOT NULL DEFAULT TRUE,
  heartbeat_interval_sec INTEGER NOT NULL DEFAULT 30,
  updated_at TIMESTAMPTZ DEFAULT NOW()
);

CREATE TABLE IF NOT EXISTS public.events (
  event_id TEXT PRIMARY KEY,
  device_id TEXT NOT NULL REFERENCES public.devices(device_id) ON DELETE CASCADE,
  boot_id TEXT,
  event_type TEXT NOT NULL DEFAULT 'DOOR_OPEN',
  door_open BOOLEAN DEFAULT TRUE,
  armed BOOLEAN DEFAULT TRUE,
  buzzer_triggered BOOLEAN DEFAULT FALSE,
  timestamp BIGINT, -- NULL when time_valid = false (never replaced by upload time)
  time_valid BOOLEAN NOT NULL DEFAULT FALSE,
  image_status TEXT NOT NULL DEFAULT 'none', -- committed | metadata_only | failed | none
  object_path TEXT,
  image_committed BOOLEAN NOT NULL DEFAULT FALSE,
  notify_intent BOOLEAN NOT NULL DEFAULT TRUE,
  provider TEXT NOT NULL DEFAULT 'supabase',
  created_at TIMESTAMPTZ DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_events_device_created ON public.events (device_id, created_at DESC);

CREATE TABLE IF NOT EXISTS public.commands (
  command_id TEXT PRIMARY KEY,
  device_id TEXT NOT NULL REFERENCES public.devices(device_id) ON DELETE CASCADE,
  type TEXT NOT NULL, -- test_buzzer | test_capture
  payload JSONB DEFAULT '{}'::jsonb,
  status TEXT NOT NULL DEFAULT 'pending', -- pending | succeeded | failed | locked | expired
  error_code TEXT,
  message TEXT,
  result_event_id TEXT,
  expires_at TIMESTAMPTZ NOT NULL,
  created_at TIMESTAMPTZ DEFAULT NOW(),
  acked_at TIMESTAMPTZ
);

CREATE TABLE IF NOT EXISTS public.fcm_tokens (
  token TEXT PRIMARY KEY,
  user_email TEXT NOT NULL,
  device_id TEXT NOT NULL,
  updated_at TIMESTAMPTZ DEFAULT NOW()
);

-- Enable Row Level Security (backend uses service_role key; public anon has no access)
ALTER TABLE public.devices ENABLE ROW LEVEL SECURITY;
ALTER TABLE public.device_configs ENABLE ROW LEVEL SECURITY;
ALTER TABLE public.events ENABLE ROW LEVEL SECURITY;
ALTER TABLE public.commands ENABLE ROW LEVEL SECURITY;
ALTER TABLE public.fcm_tokens ENABLE ROW LEVEL SECURITY;

-- Note: Create a PRIVATE Storage bucket named 'doorguard-events' in Supabase Dashboard -> Storage.
