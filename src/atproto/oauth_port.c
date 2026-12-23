#include "atproto/oauth_port.h"

static const murmur_oauth_port *s_port;

const murmur_oauth_port *
murmur_oauth_port_get(void)
{
   return s_port;
}

void
murmur_oauth_port_set(const murmur_oauth_port *port)
{
   s_port = port;
}
