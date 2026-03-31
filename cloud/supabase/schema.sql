-- LimeLocker-Cam Schema Migration
-- Run against shared LimeLocker2 Supabase project
-- Tables: evidence_photos, cameras
-- Date: 2026-03-30

-- ============================================================
-- cameras table (registered camera devices)
-- ============================================================
CREATE TABLE IF NOT EXISTS cameras (
  camera_id      TEXT PRIMARY KEY,
  operator_id    UUID NOT NULL REFERENCES auth.users(id),
  locker_id      TEXT NOT NULL,
  location       TEXT,
  installed_at   TIMESTAMPTZ DEFAULT now(),
  last_heartbeat TIMESTAMPTZ,
  status         TEXT DEFAULT 'active',
  config         JSONB
);

-- ============================================================
-- evidence_photos table (uploaded evidence metadata)
-- ============================================================
CREATE TABLE IF NOT EXISTS evidence_photos (
  id          UUID DEFAULT gen_random_uuid() PRIMARY KEY,
  booking_id  TEXT,                    -- NULL for untagged motion captures
  camera_id   TEXT NOT NULL,
  locker_id   TEXT NOT NULL,
  captured_at TIMESTAMPTZ NOT NULL,
  uploaded_at TIMESTAMPTZ DEFAULT now(),
  file_path   TEXT NOT NULL UNIQUE,
  file_size   INTEGER,
  expires_at  TIMESTAMPTZ NOT NULL,
  is_tagged   BOOLEAN DEFAULT false
);

-- Indexes
CREATE INDEX IF NOT EXISTS idx_evidence_booking ON evidence_photos(booking_id) WHERE booking_id IS NOT NULL;
CREATE INDEX IF NOT EXISTS idx_evidence_camera ON evidence_photos(camera_id);
CREATE INDEX IF NOT EXISTS idx_evidence_expires ON evidence_photos(expires_at);
CREATE INDEX IF NOT EXISTS idx_evidence_untagged ON evidence_photos(camera_id, captured_at) WHERE NOT is_tagged;

-- ============================================================
-- Row Level Security
-- ============================================================
ALTER TABLE cameras ENABLE ROW LEVEL SECURITY;
ALTER TABLE evidence_photos ENABLE ROW LEVEL SECURITY;

-- Operators see only their own cameras
CREATE POLICY "operators see own cameras" ON cameras
  FOR SELECT USING (operator_id = auth.uid());

-- Operators see only evidence from their own cameras
CREATE POLICY "operators see own evidence" ON evidence_photos
  FOR SELECT USING (camera_id IN (SELECT camera_id FROM cameras WHERE operator_id = auth.uid()));

-- Service role (Edge Functions) can INSERT evidence
CREATE POLICY "service can insert evidence" ON evidence_photos
  FOR INSERT WITH CHECK (true);

-- Service role can UPDATE cameras (heartbeat, status)
CREATE POLICY "service can update cameras" ON cameras
  FOR UPDATE USING (true);

-- ============================================================
-- Storage bucket: evidence (INSERT-only for anon key)
-- ============================================================
-- Note: Run via Supabase dashboard or supabase CLI:
-- INSERT INTO storage.buckets (id, name, public) VALUES ('evidence', 'evidence', false);

-- INSERT-only policy for anon key (Security S8)
-- No UPDATE or DELETE — only service_role (retention cron) can delete
CREATE POLICY "anon can insert evidence" ON storage.objects
  FOR INSERT WITH CHECK (bucket_id = 'evidence');

-- ============================================================
-- Auth: disable public signup (Security S7)
-- ============================================================
-- Configure via Supabase dashboard:
-- Authentication > Settings > DISABLE_SIGNUP = true
-- Operators added via invite-only flow
