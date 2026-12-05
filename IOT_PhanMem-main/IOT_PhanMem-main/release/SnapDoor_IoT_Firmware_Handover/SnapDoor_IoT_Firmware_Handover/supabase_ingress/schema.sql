-- Chạy script này trong Supabase Dashboard -> SQL Editor
create table if not exists public.snapdoor_events (
  event_id text primary key,
  device_id text not null,
  boot_id bigint,
  event_type text not null,
  door_status text,
  time_valid boolean default false,
  event_timestamp timestamptz,
  uptime_ms bigint,
  observed_ms bigint,
  confirmed_ms bigint,
  armed boolean,
  buzzer boolean,
  image_status text,
  image_path text,
  storage_provider text default 'supabase',
  sync_status text default 'SYNCED',
  raw_payload jsonb,
  created_at timestamptz not null default now(),
  updated_at timestamptz not null default now()
);

create index if not exists idx_snapdoor_events_device_time
  on public.snapdoor_events (device_id, created_at desc);
