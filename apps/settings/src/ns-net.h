/* NetworkManager's client, made in the background at start (see ns-net.c) */
#pragma once

#include <NetworkManager.h>

#include "ns-ui.h"

void      ns_net_init (void);
/* `fill` (`page`) once the client is there: at once when it is, else when NetworkManager answers */
void      ns_net_with_client (NsPage *page, NsFill fill);
/* the client; NULL before ns_net_with_client's fill runs */
NMClient *ns_net_client (void);
