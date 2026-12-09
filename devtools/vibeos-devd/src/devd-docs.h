/* The SDK's documents and templates, for a reader that is not in the source tree: an agent through vibeos-dev-mcp,
 * App Studio. A document's path is "docs/<file>" (the SDK's documents, devd_docs_dir) or "templates/<template>/<file>"
 * (devd_templates_dir); only text files of at most 256 KiB, never through a link. */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

#define DEVD_DOCS_MAX_QUERY 200
#define DEVD_DOCS_MAX_HITS  100

typedef struct {
  char  *path;
  guint  line;          /* from 1 */
  char  *text;          /* the line, at most 240 bytes */
} DevdDocHit;

void       devd_doc_hit_free  (DevdDocHit *hit);
/* every document, sorted */
char     **devd_docs_list     (void);
/* the lines with every word of `query` in them (case does not matter), at most `max` (DevdDocHit *); INVALID_ARGS
 * for an empty or too long query */
GPtrArray *devd_docs_search   (const char *query, guint max, GError **error);
/* a document's text: INVALID_ARGS for a path that is not one, FILE_NOT_FOUND for one that is not there */
char      *devd_docs_read     (const char *path, GError **error);

G_END_DECLS
