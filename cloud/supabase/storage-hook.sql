-- Storage Event Hook: auto-index evidence photos on upload
-- Fires on every upload to the 'evidence' bucket
-- Parses filename to extract metadata and INSERTs into evidence_photos
-- Date: 2026-03-30

-- ============================================================
-- Function: handle_evidence_upload()
-- ============================================================
CREATE OR REPLACE FUNCTION handle_evidence_upload()
RETURNS TRIGGER AS $$
DECLARE
  v_path       TEXT;
  v_filename   TEXT;
  v_booking_id TEXT;
  v_camera_id  TEXT;
  v_locker_id  TEXT;
  v_is_tagged  BOOLEAN;
  v_captured_at TIMESTAMPTZ;
  v_parts      TEXT[];
  v_time_parts TEXT[];
  v_name_parts TEXT[];
BEGIN
  -- Only process evidence bucket uploads
  IF NEW.bucket_id != 'evidence' THEN
    RETURN NEW;
  END IF;

  v_path := NEW.name;  -- e.g., "ML-4521/14-32-15_BARRA-01_ML-4521.jpg" or "_untagged/BARRA-01/14-32-15_BARRA-01.jpg"

  -- Split path into segments
  v_parts := string_to_array(v_path, '/');

  IF v_parts[1] = '_untagged' THEN
    -- Untagged: _untagged/{camera_id}/{filename}
    v_booking_id := NULL;
    v_camera_id := v_parts[2];
    v_filename := v_parts[3];
    v_is_tagged := false;
  ELSE
    -- Tagged: {booking_id}/{filename}
    v_booking_id := v_parts[1];
    v_filename := v_parts[2];
    v_is_tagged := true;

    -- Extract camera_id from filename: HH-MM-SS_{camera_id}[_{booking_id}].jpg
    v_name_parts := string_to_array(replace(v_filename, '.jpg', ''), '_');
    IF array_length(v_name_parts, 1) >= 2 THEN
      v_camera_id := v_name_parts[2];
    ELSE
      v_camera_id := 'UNKNOWN';
    END IF;
  END IF;

  -- Parse timestamp from filename: HH-MM-SS
  -- Combined with upload date as captured_at (best effort)
  v_captured_at := NEW.created_at;  -- Use upload time as captured_at fallback

  -- Look up locker_id from cameras table
  SELECT locker_id INTO v_locker_id FROM cameras WHERE camera_id = v_camera_id;
  IF v_locker_id IS NULL THEN
    v_locker_id := 'UNKNOWN';
  END IF;

  -- INSERT into evidence_photos (idempotent via UNIQUE file_path)
  INSERT INTO evidence_photos (
    booking_id, camera_id, locker_id, captured_at,
    file_path, file_size, expires_at, is_tagged
  ) VALUES (
    v_booking_id,
    v_camera_id,
    v_locker_id,
    v_captured_at,
    'evidence/' || v_path,
    (NEW.metadata->>'size')::INTEGER,
    v_captured_at + INTERVAL '30 days',  -- Default 30-day retention
    v_is_tagged
  )
  ON CONFLICT (file_path) DO UPDATE SET
    booking_id = EXCLUDED.booking_id,
    is_tagged = EXCLUDED.is_tagged,
    file_size = EXCLUDED.file_size;

  RETURN NEW;
END;
$$ LANGUAGE plpgsql SECURITY DEFINER;

-- ============================================================
-- Trigger: fire on INSERT to storage.objects
-- ============================================================
DROP TRIGGER IF EXISTS on_evidence_upload ON storage.objects;
CREATE TRIGGER on_evidence_upload
  AFTER INSERT ON storage.objects
  FOR EACH ROW
  WHEN (NEW.bucket_id = 'evidence')
  EXECUTE FUNCTION handle_evidence_upload();
