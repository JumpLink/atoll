/* vibeos-dev-mcp: the coding agents' way into vibeos-devd. An MCP server over stdio (one JSON-RPC message per line on
 * stdin and stdout; stderr is for its own messages) that an agent's client starts; each tool is a call to vibeos-devd
 * on the session bus (mcp-tools.c), which does the work.
 *
 * MCP's current revision, 2026-07-28, is stateless: every request names its protocol version and the client's
 * capabilities in its _meta, and server/discover says what the server supports. Clients of the revisions before it
 * (2025-11-25 and older) start with initialize instead; the server answers either way, so the agents' clients of
 * today and tomorrow can use it.
 *
 * What it takes is checked before anything is done with it: a line of at most 1 MiB, nested at most 64 deep, UTF-8
 * JSON, one JSON-RPC 2.0 message (not a batch), and each tool's arguments against its schema (mcp-tools.c). */
#include "mcp-tools.h"

#include <errno.h>
#include <gio/gio.h>
#include <glib-unix.h>
#include <json-glib/json-glib.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define MAX_LINE        (1024 * 1024)
#define MAX_DEPTH       64
#define READ_CHUNK      65536

#define LATEST          "2026-07-28"
#define LEGACY_LATEST   "2025-11-25"
#define META_VERSION    "io.modelcontextprotocol/protocolVersion"
#define META_CAPS       "io.modelcontextprotocol/clientCapabilities"
#define META_SERVER     "io.modelcontextprotocol/serverInfo"

/* JSON-RPC's and MCP's error codes */
enum {
  PARSE_ERROR = -32700,
  INVALID_REQUEST = -32600,
  METHOD_NOT_FOUND = -32601,
  INVALID_PARAMS = -32602,
  INTERNAL_ERROR = -32603,
  UNSUPPORTED_PROTOCOL_VERSION = -32022,
};

static const char *const versions[] = { LATEST, "2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05", NULL };

/* ---- input: lines ---------------------------------------------------------------------------------------------- */

/* stdin, as lines. A line longer than MAX_LINE is dropped as it comes; in its place comes OVERSIZE. */
static const char OVERSIZE[] = "";

static struct {
  GString  *buf;
  gboolean  discarding;      /* in a line that is too long: what comes before its end is dropped */
  gboolean  eof;
  GQueue    lines;           /* complete lines (char *), or OVERSIZE */
} In;

static void
take_lines (void)
{
  char *nl;

  while ((nl = memchr (In.buf->str, '\n', In.buf->len))) {
    gsize len = nl - In.buf->str;

    if (In.discarding) {
      In.discarding = FALSE;
      g_queue_push_tail (&In.lines, (gpointer) OVERSIZE);
    } else {
      char *line = g_strndup (In.buf->str, len);

      if (len && line[len - 1] == '\r')
        line[len - 1] = '\0';
      g_queue_push_tail (&In.lines, line);
    }
    g_string_erase (In.buf, 0, len + 1);
  }
  if (In.buf->len > MAX_LINE) {
    In.discarding = TRUE;
    g_string_truncate (In.buf, 0);
  } else if (In.discarding) {
    g_string_truncate (In.buf, 0);
  }
}

/* reads what stdin has, waiting up to `timeout_ms` (-1: until there is something); FALSE when nothing came */
static gboolean
fill (int timeout_ms)
{
  struct pollfd p = { .fd = STDIN_FILENO, .events = POLLIN };
  char chunk[READ_CHUNK];
  ssize_t n;
  int r;

  if (In.eof)
    return FALSE;
  do
    r = poll (&p, 1, timeout_ms);
  while (r < 0 && errno == EINTR);
  if (r <= 0)
    return FALSE;
  do
    n = read (STDIN_FILENO, chunk, sizeof chunk);
  while (n < 0 && errno == EINTR);
  if (n <= 0) {
    /* the client closed stdin: a last line without its newline still counts */
    In.eof = TRUE;
    if (In.buf->len || In.discarding)
      g_string_append_c (In.buf, '\n');
    take_lines ();
    return TRUE;
  }
  g_string_append_len (In.buf, chunk, n);
  take_lines ();
  return TRUE;
}

/* ---- output ---------------------------------------------------------------------------------------------------- */

static void
send_node (JsonNode *node)
{
  g_autofree char *text = json_to_string (node, FALSE);   /* one line: the generator escapes newlines */

  if (fputs (text, stdout) == EOF || fputc ('\n', stdout) == EOF || fflush (stdout) == EOF) {
    g_printerr ("vibeos-dev-mcp: cannot write to stdout: %s\n", g_strerror (errno));
    exit (1);
  }
}

static void
send_message (JsonNode *id, const char *key, JsonNode *value)
{
  g_autoptr (JsonBuilder) b = json_builder_new ();
  g_autoptr (JsonNode) root = NULL;

  json_builder_begin_object (b);
  json_builder_set_member_name (b, "jsonrpc");
  json_builder_add_string_value (b, "2.0");
  if (id) {
    json_builder_set_member_name (b, "id");
    json_builder_add_value (b, json_node_copy (id));
  }
  json_builder_set_member_name (b, key);
  json_builder_add_value (b, value);
  json_builder_end_object (b);
  root = json_builder_get_root (b);
  send_node (root);
}

/* an error; `id` NULL when the message's id could not be read. `data` is taken. */
static void
send_error (JsonNode *id, int code, JsonNode *data, const char *fmt, ...) G_GNUC_PRINTF (4, 5);

static void
send_error (JsonNode *id, int code, JsonNode *data, const char *fmt, ...)
{
  JsonObject *e = json_object_new ();
  g_autofree char *message = NULL;
  va_list ap;

  va_start (ap, fmt);
  message = g_strdup_vprintf (fmt, ap);
  va_end (ap);
  json_object_set_int_member (e, "code", code);
  json_object_set_string_member (e, "message", message);
  if (data)
    json_object_set_member (e, "data", data);
  send_message (id, "error", json_node_init_object (json_node_alloc (), e));
  json_object_unref (e);
}

/* ---- the protocol ---------------------------------------------------------------------------------------------- */

typedef struct {
  JsonNode   *id;
  const char *method;
  JsonObject *params;        /* never NULL (an empty object when there were none) */
  gboolean    modern;        /* answered as 2026-07-28 answers: resultType, serverInfo in _meta */
} Request;

/* the version initialize agreed on: the client speaks an older revision. NULL before it, and for 2026-07-28's
 * clients, which never send it */
static char *legacy;

static JsonObject *
server_info (void)
{
  JsonObject *o = json_object_new ();

  json_object_set_string_member (o, "name", "vibeos-dev-mcp");
  json_object_set_string_member (o, "title", "VibeOS developer tools");
  json_object_set_string_member (o, "version", VERSION);
  return o;
}

static JsonObject *
capabilities (void)
{
  JsonObject *caps = json_object_new ();
  JsonObject *tools = json_object_new ();

  json_object_set_boolean_member (tools, "listChanged", FALSE);
  json_object_set_object_member (caps, "tools", tools);
  return caps;
}

static void
send_result (Request *r, JsonObject *result)
{
  if (r->modern) {
    JsonObject *meta = json_object_has_member (result, "_meta") ? json_object_get_object_member (result, "_meta")
                                                                 : NULL;

    json_object_set_string_member (result, "resultType", "complete");
    if (!meta) {
      meta = json_object_new ();
      json_object_set_object_member (result, "_meta", meta);
    }
    json_object_set_object_member (meta, META_SERVER, server_info ());
  }
  send_message (r->id, "result", json_node_init_object (json_node_alloc (), result));
}

static gboolean
supported (const char *version)
{
  return g_strv_contains (versions, version);
}

static JsonArray *
versions_array (void)
{
  JsonArray *a = json_array_new ();

  for (int i = 0; versions[i]; i++)
    json_array_add_string_element (a, versions[i]);
  return a;
}

static void
do_initialize (Request *r)
{
  JsonObject *result = json_object_new ();
  const char *asked = json_object_get_string_member_with_default (r->params, "protocolVersion", "");

  /* the version asked for when it is one of the older ones here; otherwise the newest of them, and the client
   * decides whether it can use it */
  g_free (legacy);
  legacy = g_strdup (supported (asked) && strcmp (asked, LATEST) ? asked : LEGACY_LATEST);
  json_object_set_string_member (result, "protocolVersion", legacy);
  json_object_set_object_member (result, "capabilities", capabilities ());
  json_object_set_object_member (result, "serverInfo", server_info ());
  json_object_set_string_member (result, "instructions", mcp_tools_instructions ());
  send_result (r, result);
  json_object_unref (result);
}

static void
do_discover (Request *r)
{
  JsonObject *result = json_object_new ();

  json_object_set_array_member (result, "supportedVersions", versions_array ());
  json_object_set_object_member (result, "capabilities", capabilities ());
  json_object_set_string_member (result, "instructions", mcp_tools_instructions ());
  json_object_set_int_member (result, "ttlMs", 3600 * 1000);
  json_object_set_string_member (result, "cacheScope", "public");
  r->modern = TRUE;
  send_result (r, result);
  json_object_unref (result);
}

static void
do_tools_list (Request *r)
{
  JsonObject *result = json_object_new ();

  if (json_object_has_member (r->params, "cursor")) {
    /* one page has every tool: there is no cursor to come back with */
    send_error (r->id, INVALID_PARAMS, NULL, "there is no such cursor: tools/list has a single page");
    json_object_unref (result);
    return;
  }
  json_object_set_array_member (result, "tools", mcp_tools_list ());
  if (r->modern) {
    json_object_set_int_member (result, "ttlMs", 3600 * 1000);
    json_object_set_string_member (result, "cacheScope", "public");
  }
  send_result (r, result);
  json_object_unref (result);
}

static gboolean
same_id (JsonNode *a, JsonNode *b)
{
  if (!a || !b || json_node_get_value_type (a) != json_node_get_value_type (b))
    return FALSE;
  if (json_node_get_value_type (a) == G_TYPE_STRING)
    return !g_strcmp0 (json_node_get_string (a), json_node_get_string (b));
  return json_node_get_int (a) == json_node_get_int (b);
}

/* whether `line` is notifications/cancelled for the request `id` */
static gboolean
cancels (const char *line, JsonNode *id)
{
  g_autoptr (JsonNode) node = NULL;
  JsonObject *o, *params;

  if (line == OVERSIZE || !strstr (line, "notifications/cancelled") || strlen (line) > 65536)
    return FALSE;
  node = json_from_string (line, NULL);
  if (!node || !JSON_NODE_HOLDS_OBJECT (node))
    return FALSE;
  o = json_node_get_object (node);
  if (g_strcmp0 (json_object_get_string_member_with_default (o, "method", ""), "notifications/cancelled") ||
      json_object_has_member (o, "id") || !json_object_has_member (o, "params") ||
      !JSON_NODE_HOLDS_OBJECT (json_object_get_member (o, "params")))
    return FALSE;
  params = json_object_get_object_member (o, "params");
  return json_object_has_member (params, "requestId") &&
         JSON_NODE_HOLDS_VALUE (json_object_get_member (params, "requestId")) &&
         same_id (json_object_get_member (params, "requestId"), id);
}

/* McpIdle: waits up to `ms`, taking in what the client sends meanwhile; the request (its id is `data`) may be
 * cancelled, or the client may close stdin, which ends the wait with an answer */
static McpIdleResult
idle (guint ms, gpointer data)
{
  JsonNode *id = data;
  gint64 end = g_get_monotonic_time () / 1000 + ms;

  for (;;) {
    gint64 left = end - g_get_monotonic_time () / 1000;
    guint before = In.lines.length;

    if (left <= 0)
      return MCP_IDLE_WAIT;
    if (In.eof)
      return MCP_IDLE_ANSWER;
    fill ((int) left);
    /* only what came now can cancel it; the rest waits its turn */
    for (GList *l = g_queue_peek_nth_link (&In.lines, before); l; l = l->next)
      if (cancels (l->data, id)) {
        g_free (l->data);
        g_queue_delete_link (&In.lines, l);
        return MCP_IDLE_CANCELLED;
      }
  }
}

static void
do_tools_call (Request *r)
{
  JsonNode *name = json_object_get_member (r->params, "name");
  JsonNode *args = json_object_get_member (r->params, "arguments");
  g_autoptr (JsonObject) result = NULL;
  g_autoptr (GError) error = NULL;
  gboolean cancelled = FALSE;

  if (!name || !JSON_NODE_HOLDS_VALUE (name) || json_node_get_value_type (name) != G_TYPE_STRING) {
    send_error (r->id, INVALID_PARAMS, NULL, "tools/call needs the tool's name");
    return;
  }
  if (args && !JSON_NODE_HOLDS_OBJECT (args) && !JSON_NODE_HOLDS_NULL (args)) {
    send_error (r->id, INVALID_PARAMS, NULL, "a tool's arguments are an object");
    return;
  }
  result = mcp_tools_call (json_node_get_string (name), args && JSON_NODE_HOLDS_OBJECT (args)
                                                          ? json_node_get_object (args) : NULL,
                           idle, r->id, &cancelled, &error);
  if (cancelled)
    return;                      /* the client does not want the answer any more */
  if (!result) {
    send_error (r->id, INVALID_PARAMS, NULL, "%s", error->message);
    return;
  }
  send_result (r, result);
}

/* how deep `text` nests (outside its strings), up to MAX_DEPTH + 1: json-glib's parser goes down by recursion */
static int
depth_of (const char *text)
{
  gboolean in_string = FALSE;
  int depth = 0, deepest = 0;

  for (const char *p = text; *p; p++) {
    if (in_string) {
      if (*p == '\\' && p[1])
        p++;
      else if (*p == '"')
        in_string = FALSE;
    } else if (*p == '"') {
      in_string = TRUE;
    } else if (*p == '[' || *p == '{') {
      if (++depth > deepest && (deepest = depth) > MAX_DEPTH)
        return deepest;
    } else if (*p == ']' || *p == '}') {
      depth--;
    }
  }
  return deepest;
}

static gboolean
is_id (JsonNode *id)
{
  return JSON_NODE_HOLDS_VALUE (id) &&
         (json_node_get_value_type (id) == G_TYPE_STRING || json_node_get_value_type (id) == G_TYPE_INT64);
}

static void
handle (const char *line)
{
  g_autoptr (JsonParser) parser = NULL;
  g_autoptr (GError) error = NULL;
  JsonNode *root, *id, *method, *params;
  JsonObject *o;
  Request r = { 0 };
  g_autoptr (JsonObject) empty = NULL;
  JsonObject *meta = NULL;

  if (line == OVERSIZE) {
    send_error (NULL, INVALID_REQUEST, NULL, "a message is at most %d bytes", MAX_LINE);
    return;
  }
  if (!*line || strspn (line, " \t") == strlen (line))
    return;
  if (!g_utf8_validate (line, -1, NULL)) {
    send_error (NULL, PARSE_ERROR, NULL, "a message is UTF-8 JSON");
    return;
  }
  if (depth_of (line) > MAX_DEPTH) {
    send_error (NULL, INVALID_REQUEST, NULL, "a message nests at most %d deep", MAX_DEPTH);
    return;
  }
  parser = json_parser_new_immutable ();
  if (!json_parser_load_from_data (parser, line, -1, &error) || !(root = json_parser_get_root (parser))) {
    send_error (NULL, PARSE_ERROR, NULL, "not JSON: %s", error ? error->message : "nothing in it");
    return;
  }
  if (JSON_NODE_HOLDS_ARRAY (root)) {
    send_error (NULL, INVALID_REQUEST, NULL, "batches are not supported: one message per line");
    return;
  }
  if (!JSON_NODE_HOLDS_OBJECT (root)) {
    send_error (NULL, INVALID_REQUEST, NULL, "a message is a JSON-RPC 2.0 object");
    return;
  }
  o = json_node_get_object (root);
  id = json_object_get_member (o, "id");
  method = json_object_get_member (o, "method");
  params = json_object_get_member (o, "params");

  if (g_strcmp0 (json_object_get_string_member_with_default (o, "jsonrpc", ""), "2.0") ||
      (id && !is_id (id))) {
    send_error (id && is_id (id) ? id : NULL, INVALID_REQUEST, NULL,
                "a message is JSON-RPC 2.0 (\"jsonrpc\": \"2.0\") with a string or whole-number id");
    return;
  }
  if (!method) {
    if (json_object_has_member (o, "result") || json_object_has_member (o, "error"))
      return;                    /* an answer: this server asks the client nothing */
    send_error (id, INVALID_REQUEST, NULL, "a request names its method");
    return;
  }
  if (!JSON_NODE_HOLDS_VALUE (method) || json_node_get_value_type (method) != G_TYPE_STRING) {
    send_error (id, INVALID_REQUEST, NULL, "a method is a string");
    return;
  }
  r.method = json_node_get_string (method);
  if (!id)
    return;                      /* a notification (initialized, cancelled for a request already answered…) */
  r.id = id;
  if (params && !JSON_NODE_HOLDS_OBJECT (params)) {
    send_error (id, INVALID_PARAMS, NULL, "params is an object");
    return;
  }
  r.params = params ? json_node_get_object (params) : (empty = json_object_new ());

  if (json_object_has_member (r.params, "_meta")) {
    JsonNode *m = json_object_get_member (r.params, "_meta");

    if (!JSON_NODE_HOLDS_OBJECT (m)) {
      send_error (id, INVALID_PARAMS, NULL, "_meta is an object");
      return;
    }
    meta = json_node_get_object (m);
  }

  if (!strcmp (r.method, "initialize")) {
    do_initialize (&r);
    return;
  }
  if (!strcmp (r.method, "ping")) {
    g_autoptr (JsonObject) nothing = json_object_new ();

    r.modern = meta && json_object_has_member (meta, META_VERSION);
    send_result (&r, nothing);
    return;
  }

  /* the version this request is in: its _meta's (2026-07-28 on), or initialize's */
  if (meta && json_object_has_member (meta, META_VERSION)) {
    JsonNode *v = json_object_get_member (meta, META_VERSION);
    JsonNode *caps = json_object_get_member (meta, META_CAPS);
    const char *version;

    if (!JSON_NODE_HOLDS_VALUE (v) || json_node_get_value_type (v) != G_TYPE_STRING) {
      send_error (id, INVALID_PARAMS, NULL, "%s is a string", META_VERSION);
      return;
    }
    version = json_node_get_string (v);
    if (!supported (version)) {
      JsonObject *data = json_object_new ();

      json_object_set_array_member (data, "supported", versions_array ());
      json_object_set_string_member (data, "requested", version);
      send_error (id, UNSUPPORTED_PROTOCOL_VERSION, json_node_init_object (json_node_alloc (), data),
                  "protocol version not supported");
      json_object_unref (data);
      return;
    }
    if (!caps || !JSON_NODE_HOLDS_OBJECT (caps)) {
      send_error (id, INVALID_PARAMS, NULL, "a request's _meta has %s, an object", META_CAPS);
      return;
    }
    r.modern = !strcmp (version, LATEST);
  } else if (!legacy && strcmp (r.method, "server/discover")) {
    send_error (id, INVALID_PARAMS, NULL, "a request's _meta names its protocol version (%s) and the client's "
                "capabilities (%s), or the client sends initialize first", META_VERSION, META_CAPS);
    return;
  }

  if (!strcmp (r.method, "server/discover"))
    do_discover (&r);
  else if (!strcmp (r.method, "tools/list"))
    do_tools_list (&r);
  else if (!strcmp (r.method, "tools/call"))
    do_tools_call (&r);
  else
    send_error (id, METHOD_NOT_FOUND, NULL, "there is no method %s here: this server has tools only",
                strlen (r.method) > 64 ? "(that name)" : r.method);
}

/* ---- main ------------------------------------------------------------------------------------------------------ */

/* stdout is the protocol's: anything GLib would print goes to stderr */
static void
print_to_stderr (const char *text)
{
  fputs (text, stderr);
}

int
main (int argc, char **argv)
{
  if (argc > 1) {
    if (!strcmp (argv[1], "--version")) {
      printf ("vibeos-dev-mcp %s\n", VERSION);
      return 0;
    }
    fprintf (stderr, "usage: %s\n"
             "vibeos-dev-mcp is an MCP server on stdin and stdout: a coding agent's client starts it (see "
             "/usr/share/vibeos-sdk/docs/agents.md).\n", argv[0]);
    return argc == 2 && !strcmp (argv[1], "--help") ? 0 : 2;
  }
  signal (SIGPIPE, SIG_IGN);
  g_set_print_handler (print_to_stderr);
  In.buf = g_string_new (NULL);
  g_queue_init (&In.lines);

  for (;;) {
    char *line = g_queue_pop_head (&In.lines);

    if (!line) {
      if (In.eof)
        break;
      fill (-1);
      continue;
    }
    handle (line);
    if (line != OVERSIZE)
      g_free (line);
  }
  g_string_free (In.buf, TRUE);
  g_free (legacy);
  return 0;
}
