/* vibeos-dev-mcp's tools: each one is a call (or a few) to vibeos-devd (vibeos.Devd1, on the session bus), which does
 * the work. Nothing here decides anything devd decides: the adapter checks its arguments, calls, and puts the answer
 * into MCP's shape. */
#pragma once

#include <json-glib/json-glib.h>

G_BEGIN_DECLS

#define MCP_TOOLS_ERROR mcp_tools_error_quark ()
GQuark mcp_tools_error_quark (void);

typedef enum {
  MCP_TOOLS_ERROR_UNKNOWN_TOOL,      /* a protocol error (-32602), not a tool's */
} McpToolsError;

typedef enum {
  MCP_IDLE_WAIT,            /* go on waiting */
  MCP_IDLE_ANSWER,          /* answer now, with what there is (the client closed stdin: it is leaving) */
  MCP_IDLE_CANCELLED,       /* the client cancelled the request: no answer */
} McpIdleResult;

/* What a tool that waits (vibe_job_status with wait_seconds) calls between its looks at the job: it waits up to `ms`
 * milliseconds, reading what the client sends meanwhile. */
typedef McpIdleResult (*McpIdle) (guint ms, gpointer data);

/* tools/list's tools (a new array) */
JsonArray  *mcp_tools_list     (void);
/* tools/call: a CallToolResult ({content, structuredContent, isError}), with isError for a tool's failure (bad
 * arguments, devd's refusal), or NULL with MCP_TOOLS_ERROR_UNKNOWN_TOOL for a tool there is not. `arguments` may be
 * NULL. *cancelled is TRUE when the client cancelled it (no answer is sent then). */
JsonObject *mcp_tools_call     (const char *name, JsonObject *arguments, McpIdle idle, gpointer idle_data,
                                gboolean *cancelled, GError **error);
/* what an agent is told about the server as a whole (initialize's and server/discover's instructions) */
const char *mcp_tools_instructions (void);

G_END_DECLS
