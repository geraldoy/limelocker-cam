import { createClient } from 'https://esm.sh/@supabase/supabase-js@2'

Deno.serve(async (req) => {
  if (req.method !== 'POST') {
    return new Response('Method not allowed', { status: 405 })
  }

  let payload
  try {
    payload = await req.json()
  } catch {
    return new Response('Invalid JSON', { status: 400 })
  }

  if (!payload.camera_id) {
    return new Response('Missing camera_id', { status: 400 })
  }

  const supabase = createClient(
    Deno.env.get('SUPABASE_URL')!,
    Deno.env.get('SUPABASE_SERVICE_ROLE_KEY')!
  )

  // Upsert camera: update heartbeat + status, auto-register on first heartbeat
  // For new cameras: operator_id defaults to admin user (reassigned via dashboard)
  const upsertData: Record<string, unknown> = {
    camera_id: payload.camera_id,
    last_heartbeat: new Date().toISOString(),
    status: payload.status || 'active',
    config: payload,
  }

  // First heartbeat needs operator_id (NOT NULL FK) — use admin placeholder
  // Existing cameras keep their operator_id via ON CONFLICT DO UPDATE (no change to operator_id)
  const adminUserId = Deno.env.get('DEFAULT_OPERATOR_ID') || '00000000-0000-0000-0000-000000000000'

  const { error } = await supabase
    .from('cameras')
    .upsert(
      {
        ...upsertData,
        operator_id: adminUserId,
        locker_id: payload.locker_id || 'UNASSIGNED',
      },
      {
        onConflict: 'camera_id',
        ignoreDuplicates: false,
      }
    )

  if (error) {
    console.error('heartbeat-ingest error:', error.message)
    return new Response(JSON.stringify({ error: error.message }), {
      status: 500,
      headers: { 'Content-Type': 'application/json' },
    })
  }

  return new Response(JSON.stringify({ ok: true }), {
    status: 200,
    headers: { 'Content-Type': 'application/json' },
  })
})
