import { createClient } from 'https://esm.sh/@supabase/supabase-js@2'

Deno.serve(async (_req) => {
  const supabase = createClient(
    Deno.env.get('SUPABASE_URL')!,
    Deno.env.get('SUPABASE_SERVICE_ROLE_KEY')! // service_role for DELETE permission
  )

  let totalDeleted = 0
  let totalErrors = 0
  const startTime = Date.now()

  while (true) {
    // Fetch batch of expired photos (1000 per iteration)
    const { data: expired, error } = await supabase
      .from('evidence_photos')
      .select('id, file_path')
      .lt('expires_at', new Date().toISOString())
      .limit(1000)

    if (error) {
      console.error('retention-cleanup query error:', error.message)
      return new Response(JSON.stringify({ error: error.message }), {
        status: 500,
        headers: { 'Content-Type': 'application/json' },
      })
    }

    if (!expired || expired.length === 0) break

    // Delete from Storage first (service_role has DELETE permission)
    const filePaths = expired.map((p) => p.file_path)
    const { error: storageError } = await supabase.storage
      .from('evidence')
      .remove(filePaths)

    if (storageError) {
      console.error('retention-cleanup storage error:', storageError.message)
      totalErrors += filePaths.length
      // Continue anyway — orphaned DB rows will be retried next run
    }

    // Delete DB rows
    const ids = expired.map((p) => p.id)
    const { error: dbError } = await supabase
      .from('evidence_photos')
      .delete()
      .in('id', ids)

    if (dbError) {
      console.error('retention-cleanup db error:', dbError.message)
      totalErrors += ids.length
    } else {
      totalDeleted += ids.length
    }
  }

  const duration = Date.now() - startTime
  console.log(`retention-cleanup: deleted=${totalDeleted}, errors=${totalErrors}, duration=${duration}ms`)

  return new Response(
    JSON.stringify({
      deleted: totalDeleted,
      errors: totalErrors,
      duration_ms: duration,
    }),
    {
      status: 200,
      headers: { 'Content-Type': 'application/json' },
    }
  )
})
