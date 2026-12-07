import { createClient } from "https://esm.sh/@supabase/supabase-js@2";

const BUCKET = "door-images";
const FIREBASE_INGRESS = (
  Deno.env.get("FIREBASE_INGRESS_URL") ?? "https://firebase-ingress.onrender.com"
).replace(/\/+$/, "");

function json(status: number, body: unknown) {
  return new Response(JSON.stringify(body), {
    status,
    headers: { "Content-Type": "application/json" },
  });
}

function normalizePath(rawPathname: string): string {
  const idx = rawPathname.indexOf("/api/");
  return idx >= 0 ? rawPathname.slice(idx) : rawPathname;
}

async function forwardToFirebase(
  path: string,
  method: string,
  headers: Record<string, string>,
  body?: BodyInit
): Promise<Response | null> {
  try {
    const ctrl = new AbortController();
    const timer = setTimeout(() => ctrl.abort(), 8000);
    const res = await fetch(`${FIREBASE_INGRESS}${path}`, {
      method,
      headers,
      body,
      signal: ctrl.signal,
    });
    clearTimeout(timer);
    return res;
  } catch {
    return null;
  }
}

Deno.serve(async (req: Request) => {
  const auth = req.headers.get("authorization") ?? "";
  if (!auth.startsWith("Bearer ")) {
    return json(401, { error: "missing_token" });
  }
  const token = auth.slice("Bearer ".length).trim();
  const expectedToken = Deno.env.get("SNAPDOOR_DEVICE_TOKEN") ?? "";
  if (!expectedToken || token !== expectedToken) {
    return json(401, { error: "invalid_token" });
  }

  const supabaseUrl = Deno.env.get("SUPABASE_URL")!;
  const serviceRoleKey = Deno.env.get("SUPABASE_SERVICE_ROLE_KEY")!;
  const supabase = createClient(supabaseUrl, serviceRoleKey);

  const path = normalizePath(new URL(req.url).pathname);

  // Proxy device control APIs (config, heartbeat, commands, ack) to Firebase Ingress
  if (
    path.startsWith("/api/devices/") ||
    path.startsWith("/api/commands/")
  ) {
    const reqBody =
      req.method === "GET" || req.method === "HEAD"
        ? undefined
        : new Uint8Array(await req.arrayBuffer());
    const fwdHeaders: Record<string, string> = { Authorization: auth };
    const ct = req.headers.get("content-type");
    if (ct) fwdHeaders["Content-Type"] = ct;
    const fbRes = await forwardToFirebase(path, req.method, fwdHeaders, reqBody);
    if (!fbRes) {
      return json(504, { error: "firebase_upstream_timeout" });
    }
    const text = await fbRes.text();
    return new Response(text, {
      status: fbRes.status,
      headers: { "Content-Type": "application/json" },
    });
  }

  // 1) PUT /api/events/{event_id}/image
  const imgMatch = path.match(/^\/api\/events\/([^/]+)\/image$/);
  if (req.method === "PUT" && imgMatch) {
    const eventId = decodeURIComponent(imgMatch[1]);
    const contentType = req.headers.get("content-type") ?? "";
    if (!contentType.includes("image/jpeg")) {
      return json(400, { error: "invalid_content_type" });
    }
    const bytes = new Uint8Array(await req.arrayBuffer());
    if (bytes.byteLength === 0 || bytes.byteLength > 512 * 1024) {
      return json(413, { error: "invalid_image_size" });
    }

    const objectPath = `events/${eventId}.jpg`;
    const { data: existing } = await supabase.storage
      .from(BUCKET)
      .list("events", { search: `${eventId}.jpg` });
    const alreadyExists = (existing ?? []).some((f) => f.name === `${eventId}.jpg`);

    const { error: uploadErr } = await supabase.storage
      .from(BUCKET)
      .upload(objectPath, bytes, {
        contentType: "image/jpeg",
        upsert: true,
      });

    if (uploadErr) {
      return json(500, { error: "storage_upload_failed", detail: uploadErr.message });
    }

    // Forward image to Firebase Ingress in background so ESP32 gets 200 immediately
    const bgImg = forwardToFirebase(
      path,
      "PUT",
      { Authorization: auth, "Content-Type": "image/jpeg" },
      bytes
    );
    // @ts-ignore Supabase EdgeRuntime
    if (typeof EdgeRuntime !== "undefined" && EdgeRuntime.waitUntil) {
      // @ts-ignore Supabase EdgeRuntime
      EdgeRuntime.waitUntil(bgImg);
    }

    return json(200, {
      event_id: eventId,
      object_path: objectPath,
      committed: true,
      duplicate: alreadyExists,
      provider: "supabase",
    });
  }

  // 2) PUT /api/events/{event_id}
  const metaMatch = path.match(/^\/api\/events\/([^/]+)$/);
  if (req.method === "PUT" && metaMatch) {
    const eventId = decodeURIComponent(metaMatch[1]);
    const rawText = await req.text();
    let body: Record<string, unknown>;
    try {
      body = JSON.parse(rawText);
    } catch {
      return json(400, { error: "invalid_json" });
    }

    if (body.event_id && body.event_id !== eventId) {
      return json(400, { error: "event_id_mismatch" });
    }

    const imageStatus = String(body.image_status ?? "");
    const objectPath = `events/${eventId}.jpg`;
    let imageCommitted = false;

    if (imageStatus === "OK") {
      const { data: files } = await supabase.storage
        .from(BUCKET)
        .list("events", { search: `${eventId}.jpg` });
      imageCommitted = (files ?? []).some((f) => f.name === `${eventId}.jpg`);
      if (!imageCommitted) {
        return json(409, { error: "image_missing" });
      }
    }

    const { data: existingRow } = await supabase.from("snapdoor_events")
      .select("event_id")
      .eq("event_id", eventId)
      .maybeSingle();

    const { error: upsertErr } = await supabase.from("snapdoor_events").upsert({
      event_id: eventId,
      device_id: String(body.device_id ?? ""),
      boot_id: typeof body.boot_id === "number" ? body.boot_id : null,
      event_type: String(body.event_type ?? "UNKNOWN"),
      door_status: body.door_status ? String(body.door_status) : null,
      time_valid: Boolean(body.time_valid),
      event_timestamp: body.time_valid && body.timestamp ? String(body.timestamp) : null,
      uptime_ms: typeof body.uptime_ms === "number" ? body.uptime_ms : null,
      observed_ms: typeof body.observed_ms === "number" ? body.observed_ms : null,
      confirmed_ms: typeof body.confirmed_ms === "number" ? body.confirmed_ms : null,
      armed: typeof body.armed === "boolean" ? body.armed : null,
      buzzer: typeof body.buzzer === "boolean" ? body.buzzer : null,
      image_status: imageStatus || null,
      image_path: imageCommitted ? objectPath : null,
      storage_provider: "supabase+firebase",
      sync_status: "SYNCED",
      raw_payload: body,
      updated_at: new Date().toISOString(),
    });

    if (upsertErr) {
      return json(500, { error: "db_upsert_failed", detail: upsertErr.message });
    }

    // Forward metadata to Firebase Ingress in background
    const bgMeta = forwardToFirebase(
      path,
      "PUT",
      { Authorization: auth, "Content-Type": "application/json" },
      rawText
    );
    // @ts-ignore Supabase EdgeRuntime
    if (typeof EdgeRuntime !== "undefined" && EdgeRuntime.waitUntil) {
      // @ts-ignore Supabase EdgeRuntime
      EdgeRuntime.waitUntil(bgMeta);
    }

    return json(200, {
      event_id: eventId,
      committed: true,
      image_committed: imageCommitted,
      created: !existingRow,
      provider: "supabase",
    });
  }

  return json(404, { error: "not_found", path });
});
