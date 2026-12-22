/* The tunnel around an app that takes the memory of the services (arena.h). */
#pragma once

/* Remembers the tunnel that runs or is starting, and closes it. A second
 * call before svc_vpn_resume changes nothing. */
void svc_vpn_pause(void);
/* Starts the remembered tunnel again. Until it is connected, its start has
 * ended with an error or someone has closed it, the task pool stays held for
 * everything else (svc_tasks_hold), so that no request goes out beside it.
 * Without a remembered tunnel the pool is free at once. */
void svc_vpn_resume(void);
