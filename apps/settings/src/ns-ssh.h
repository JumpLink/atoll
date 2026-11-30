/* Network and internet's SSH row (see ns-ssh.c) */
#pragma once

#include "ns-ui.h"

/* the row, at the end of `group` on `page`: hidden where there is no OpenSSH server */
void ns_ssh_row (NsPage *page, GtkWidget *group);
