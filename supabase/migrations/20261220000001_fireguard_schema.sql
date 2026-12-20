-- =====================================================================
--  FireGuard — cloud schema (Supabase / PostgreSQL)
--  CPC357 IoT Architecture & Smart Applications (SDG 11)
--
--  Data flow:
--    NodeMCU (ESP8266) --HTTPS POST--> public.readings   (Supabase REST API)
--    BEFORE INSERT trigger  -> cloud-side risk evaluation (independent of device)
--    AFTER  INSERT trigger  -> public.events when the cloud risk level changes
--    Views / RPC            -> analytics for the dashboard (hourly stats, history)
--    public.device_config   <- dashboard writes thresholds / mute / vent mode
--                           -> device polls it (remote control)
-- =====================================================================

-- ---------------------------------------------------------------------
-- 1. Device configuration (one row per node) — also the remote-control channel
-- ---------------------------------------------------------------------
create table public.device_config (
  device_id            text primary key,
  location             text        not null default '',
  temp_warn_c          real        not null default 40,   -- heat WARNING  (fixed temperature)
  temp_danger_c        real        not null default 55,   -- heat DANGER   (fixed temperature)
  rise_warn_c_per_min  real        not null default 5,    -- heat WARNING  (rate-of-rise)
  flame_threshold      integer     not null default 300,  -- flame_level 0-1023 above this = flame
  exit_block_s         integer     not null default 10,   -- seconds obstructed before "blocked"
  vent_mode            text        not null default 'auto'
                       check (vent_mode in ('auto', 'open', 'closed')),
  mute_until           timestamptz,                       -- alarm silenced until this time
  updated_at           timestamptz not null default now(),
  check (temp_warn_c < temp_danger_c),
  check (flame_threshold between 1 and 1023),
  check (exit_block_s between 1 and 3600)
);

comment on table public.device_config is
  'Per-node thresholds and remote commands. Written by the dashboard, polled by the device.';

-- ---------------------------------------------------------------------
-- 2. Raw telemetry from the device (every 5 s)
-- ---------------------------------------------------------------------
create table public.readings (
  id               bigint generated always as identity primary key,
  device_id        text        not null references public.device_config (device_id),
  created_at       timestamptz not null default now(),
  -- sent by the device
  uptime_s         integer,
  temp_c           real,          -- DHT22
  humidity         real,          -- DHT22
  temp_rise        real,          -- device-side rate-of-rise, degC per minute
  flame_level      integer,       -- 0 (no IR) .. 1023 (strong IR) from flame sensor AO
  flame            boolean,       -- device decision
  exit_dist_cm     real,          -- ultrasonic distance (-1 / null if IR sensor or no echo)
  exit_blocked     boolean,       -- obstructed longer than exit_block_s
  motion           boolean,       -- PIR output right now
  last_motion_s    integer,       -- seconds since PIR last saw someone (-1 = never)
  risk_level       smallint,      -- device decision 0..3
  vent_open        boolean,       -- servo position
  alarm_muted      boolean,
  rssi             integer,       -- WiFi signal strength, dBm
  -- filled in by the cloud trigger (never by the device)
  cloud_temp_rise  real,          -- degC per minute, computed from stored history
  cloud_level_raw  smallint,      -- instant cloud risk level
  cloud_level      smallint,      -- smoothed cloud risk level (fast up, slow down)
  cloud_reason     text,
  check (temp_c is null or temp_c between -40 and 125),
  check (humidity is null or humidity between 0 and 100),
  check (flame_level is null or flame_level between 0 and 1023),
  check (risk_level is null or risk_level between 0 and 3)
);

create index readings_device_time_idx on public.readings (device_id, created_at desc);

-- ---------------------------------------------------------------------
-- 3. Events: every change of the cloud risk level
-- ---------------------------------------------------------------------
create table public.events (
  id             bigint generated always as identity primary key,
  device_id      text        not null references public.device_config (device_id),
  created_at     timestamptz not null default now(),
  reading_id     bigint      references public.readings (id) on delete set null,
  from_level     smallint,
  to_level       smallint    not null,
  label          text        not null,
  reason         text,
  temp_c         real,
  flame_level    integer,
  exit_blocked   boolean,
  people_nearby  boolean,     -- PIR saw someone in the last 5 minutes
  acknowledged   boolean     not null default false
);

create index events_device_time_idx on public.events (device_id, created_at desc);

-- ---------------------------------------------------------------------
-- 4. Helpers
-- ---------------------------------------------------------------------
create or replace function public.risk_label(level smallint)
returns text
language sql
immutable
set search_path = ''
as $$
  select case level when 0 then 'NORMAL' when 1 then 'WARNING'
                    when 2 then 'DANGER' when 3 then 'FIRE' else 'UNKNOWN' end;
$$;

-- ---------------------------------------------------------------------
-- 5. Cloud-side risk evaluation (runs for every new reading)
--    Independent of the device: uses the thresholds stored in the cloud and
--    its own rate-of-rise calculated from stored history.
-- ---------------------------------------------------------------------
create or replace function public.evaluate_reading()
returns trigger
language plpgsql
security definer
set search_path = ''
as $$
declare
  cfg          public.device_config%rowtype;
  prev_temp    real;
  prev_time    timestamptz;
  heat_warn    boolean;
  heat_danger  boolean;
  has_flame    boolean;
  blocked      boolean;
  raw_level    smallint;
  recent_max   smallint;
  reasons      text[] := '{}';
begin
  -- never trust cloud_* columns from the client
  new.created_at := now();

  select * into cfg from public.device_config where device_id = new.device_id;

  -- rate-of-rise: compare with the reading closest to 60 s ago (45 s .. 3 min window)
  select r.temp_c, r.created_at into prev_temp, prev_time
  from public.readings r
  where r.device_id = new.device_id
    and r.temp_c is not null
    and r.created_at <= now() - interval '45 seconds'
    and r.created_at >= now() - interval '3 minutes'
  order by r.created_at desc
  limit 1;

  if prev_temp is not null and new.temp_c is not null then
    new.cloud_temp_rise := round(((new.temp_c - prev_temp)
        / (extract(epoch from (now() - prev_time)) / 60.0))::numeric, 2);
  else
    new.cloud_temp_rise := null;
  end if;

  heat_danger := coalesce(new.temp_c >= cfg.temp_danger_c, false);
  heat_warn   := heat_danger
                 or coalesce(new.temp_c >= cfg.temp_warn_c, false)
                 or coalesce(new.cloud_temp_rise >= cfg.rise_warn_c_per_min, false);
  has_flame   := coalesce(new.flame_level >= cfg.flame_threshold, false);
  blocked     := coalesce(new.exit_blocked, false);

  if has_flame then reasons := reasons || 'flame detected'::text; end if;
  if heat_danger then reasons := reasons || 'very high temperature'::text;
  elsif coalesce(new.temp_c >= cfg.temp_warn_c, false) then reasons := reasons || 'high temperature'::text;
  end if;
  if coalesce(new.cloud_temp_rise >= cfg.rise_warn_c_per_min, false) then
    reasons := reasons || 'temperature rising fast'::text;
  end if;
  if blocked then reasons := reasons || 'escape route blocked'::text; end if;

  raw_level := case
    when has_flame and heat_warn then 3          -- two independent sensors agree
    when has_flame or heat_danger then 2
    when heat_warn or blocked     then 1
    else 0 end;

  -- smoothing: escalate immediately, de-escalate only after 3 calmer readings (~15 s)
  select max(s.cloud_level_raw) into recent_max
  from (select r.cloud_level_raw from public.readings r
        where r.device_id = new.device_id
        order by r.created_at desc, r.id desc limit 2) s;

  new.cloud_level_raw := raw_level;
  new.cloud_level     := greatest(raw_level, coalesce(recent_max, raw_level));
  new.cloud_reason    := nullif(array_to_string(reasons, ', '), '');
  return new;
end;
$$;

create trigger readings_evaluate
  before insert on public.readings
  for each row execute function public.evaluate_reading();

-- ---------------------------------------------------------------------
-- 6. Event log: write an event whenever the cloud level changes
-- ---------------------------------------------------------------------
create or replace function public.log_level_change()
returns trigger
language plpgsql
security definer
set search_path = ''
as $$
declare
  prev_level smallint;
begin
  select r.cloud_level into prev_level
  from public.readings r
  where r.device_id = new.device_id and r.id < new.id
  order by r.id desc
  limit 1;

  if prev_level is distinct from new.cloud_level
     and not (prev_level is null and new.cloud_level = 0) then
    insert into public.events (device_id, reading_id, from_level, to_level, label, reason,
                               temp_c, flame_level, exit_blocked, people_nearby)
    values (new.device_id, new.id, prev_level, new.cloud_level,
            public.risk_label(new.cloud_level),
            coalesce(new.cloud_reason, 'all sensors back to normal'),
            new.temp_c, new.flame_level, new.exit_blocked,
            coalesce(new.motion, false)
              or (new.last_motion_s is not null and new.last_motion_s between 0 and 300));
  end if;
  return null;
end;
$$;

create trigger readings_log_level_change
  after insert on public.readings
  for each row execute function public.log_level_change();

-- keep updated_at fresh on config changes
create or replace function public.touch_updated_at()
returns trigger
language plpgsql
set search_path = ''
as $$
begin
  new.updated_at := now();
  return new;
end;
$$;

create trigger device_config_touch
  before update on public.device_config
  for each row execute function public.touch_updated_at();

-- ---------------------------------------------------------------------
-- 7. Analytics views (security_invoker so RLS of the caller applies)
-- ---------------------------------------------------------------------

-- latest status per device, with online flag
create view public.v_latest
with (security_invoker = true) as
select distinct on (r.device_id)
  r.*,
  public.risk_label(r.cloud_level) as cloud_label,
  (now() - r.created_at) < interval '30 seconds' as online,
  extract(epoch from (now() - r.created_at))::integer as age_s
from public.readings r
order by r.device_id, r.created_at desc, r.id desc;

-- hourly statistics (Malaysia time), last 7 days
create view public.v_hourly_stats
with (security_invoker = true) as
select
  r.device_id,
  date_trunc('hour', r.created_at at time zone 'Asia/Kuala_Lumpur') as hour_myt,
  count(*)                                                 as samples,
  round(avg(r.temp_c)::numeric, 1)                         as avg_temp_c,
  round(max(r.temp_c)::numeric, 1)                         as max_temp_c,
  round(avg(r.humidity)::numeric, 1)                       as avg_humidity,
  round(max(r.cloud_temp_rise)::numeric, 2)                as max_rise_c_per_min,
  round(100.0 * avg((r.flame_level >= c.flame_threshold)::int), 1) as flame_pct,
  round(100.0 * avg(coalesce(r.exit_blocked, false)::int), 1)      as exit_blocked_pct,
  round(100.0 * avg(coalesce(r.motion, false)::int), 1)            as occupancy_pct,
  max(r.cloud_level)                                       as max_level,
  round(100.0 * avg((r.cloud_level > 0)::int), 1)          as alert_pct
from public.readings r
join public.device_config c using (device_id)
where r.created_at > now() - interval '7 days'
group by r.device_id, 2
order by 2 desc;

-- daily summary of events
create view public.v_daily_events
with (security_invoker = true) as
select
  e.device_id,
  (e.created_at at time zone 'Asia/Kuala_Lumpur')::date as day_myt,
  count(*) filter (where e.to_level = 1) as warnings,
  count(*) filter (where e.to_level = 2) as dangers,
  count(*) filter (where e.to_level = 3) as fires,
  count(*) filter (where e.to_level >= 1 and e.people_nearby) as alerts_with_people
from public.events e
group by e.device_id, 2
order by 2 desc;

-- device-facing config view: epoch times so the microcontroller needs no date parsing
create view public.v_device_config
with (security_invoker = true) as
select
  c.device_id, c.temp_warn_c, c.temp_danger_c, c.rise_warn_c_per_min,
  c.flame_threshold, c.exit_block_s, c.vent_mode,
  coalesce(extract(epoch from c.mute_until)::bigint, 0) as mute_until_epoch,
  extract(epoch from now())::bigint                    as server_epoch
from public.device_config c;

-- history for charts, auto-bucketed to at most ~300 points
create or replace function public.get_history(p_device_id text, p_minutes integer)
returns table (
  t timestamptz, temp_c real, humidity real, flame_level integer,
  exit_dist_cm real, cloud_level smallint, cloud_temp_rise real, motion boolean, exit_blocked boolean
)
language sql
stable
security invoker
set search_path = ''
as $$
  with params as (
    select greatest(5, (least(greatest(p_minutes, 1), 10080) * 60) / 300) as bucket_s
  )
  select
    date_bin(make_interval(secs => p.bucket_s), r.created_at, timestamptz '2026-01-01') as t,
    avg(r.temp_c)::real,
    avg(r.humidity)::real,
    max(r.flame_level),
    min(nullif(r.exit_dist_cm, -1))::real,
    max(r.cloud_level),
    max(r.cloud_temp_rise)::real,
    bool_or(r.motion),
    bool_or(r.exit_blocked)
  from public.readings r, params p
  where r.device_id = p_device_id
    and r.created_at > now() - make_interval(mins => least(greatest(p_minutes, 1), 10080))
  group by 1
  order by 1;
$$;

-- ---------------------------------------------------------------------
-- 8. Access control: explicit grants + Row Level Security
--    anon = the publishable key used by the device and the dashboard.
-- ---------------------------------------------------------------------
alter table public.device_config enable row level security;
alter table public.readings      enable row level security;
alter table public.events        enable row level security;

revoke all on public.device_config, public.readings, public.events from anon, authenticated;

-- device_config: everyone may read; dashboard may change only the control columns
grant select on public.device_config to anon, authenticated;
grant update (temp_warn_c, temp_danger_c, rise_warn_c_per_min, flame_threshold,
              exit_block_s, vent_mode, mute_until)
  on public.device_config to anon, authenticated;
create policy "config readable"  on public.device_config for select to anon, authenticated using (true);
create policy "config controllable" on public.device_config for update to anon, authenticated
  using (true) with check (true);

-- readings: everyone may read; device may insert only sensor columns (cloud_* is server-only)
grant select on public.readings to anon, authenticated;
grant insert (device_id, uptime_s, temp_c, humidity, temp_rise, flame_level, flame,
              exit_dist_cm, exit_blocked, motion, last_motion_s, risk_level,
              vent_open, alarm_muted, rssi)
  on public.readings to anon, authenticated;
create policy "readings readable" on public.readings for select to anon, authenticated using (true);
create policy "readings from known devices" on public.readings for insert to anon, authenticated
  with check (device_id in (select c.device_id from public.device_config c));

-- events: read + acknowledge only (rows are created by the trigger)
grant select on public.events to anon, authenticated;
grant update (acknowledged) on public.events to anon, authenticated;
create policy "events readable" on public.events for select to anon, authenticated using (true);
create policy "events acknowledgeable" on public.events for update to anon, authenticated
  using (true) with check (true);

grant select on public.v_latest, public.v_hourly_stats, public.v_daily_events, public.v_device_config
  to anon, authenticated;
grant execute on function public.get_history(text, integer) to anon, authenticated;
grant execute on function public.risk_label(smallint) to anon, authenticated;

-- trigger functions are not callable through the API
revoke execute on function public.evaluate_reading()  from public, anon, authenticated;
revoke execute on function public.log_level_change()  from public, anon, authenticated;
revoke execute on function public.touch_updated_at()  from public, anon, authenticated;

-- ---------------------------------------------------------------------
-- 9. Realtime: push new readings / events / config changes to the dashboard
-- ---------------------------------------------------------------------
alter publication supabase_realtime add table public.readings, public.events, public.device_config;

-- ---------------------------------------------------------------------
-- 10. The prototype node
-- ---------------------------------------------------------------------
insert into public.device_config (device_id, location)
values ('fireguard-node-01', 'Block A, Level 3 corridor (prototype)');
