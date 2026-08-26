#ifndef MONAD_ENTRY_H
#define MONAD_ENTRY_H

/*
 * Called once from example_entry(), after wlan_network() has opened the
 * interface. Registers the ATMN command table and, if MONAD_AUTOSTART is
 * set, launches the configured role.
 */
void monad_entry(void);

#endif /* MONAD_ENTRY_H */
