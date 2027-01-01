"""E0 wire order. Waiters overlap, the four stages under the lock do not."""

S1_DIAG = ('map_calls', 'release_calls', 'lock_wait_ms', 'update_us',
           'publish_us', 'sync_us', 'validate_us')

# D8 counts successful drains by shape, then answered calls and exceptions.
# revoke_joined counts joined peer commands (one or two leases, one sync saved); an
# answered call consumes an already completed slot from a joined release.
S1_REVOKES = ('revoke_solo', 'revoke_dual_prd', 'revoke_joined', 'revoke_answered',
              'revoke_busy', 'revoke_incomplete', 'revoke_errors')
