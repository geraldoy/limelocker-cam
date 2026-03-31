-- Schedule retention cleanup: daily at 03:00 UTC (midnight BRT)
-- Requires pg_cron and pg_net extensions enabled in Supabase

SELECT cron.schedule(
  'retention-cleanup',
  '0 3 * * *',
  $$
  SELECT net.http_post(
    url := current_setting('app.settings.supabase_url') || '/functions/v1/retention-cleanup',
    headers := jsonb_build_object(
      'Authorization', 'Bearer ' || current_setting('app.settings.service_role_key'),
      'Content-Type', 'application/json'
    ),
    body := '{}'::jsonb
  );
  $$
);
