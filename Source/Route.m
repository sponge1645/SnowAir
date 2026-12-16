#import <Network/Network.h>
#include <stdio.h>
// Observe a UDP path to the actual sending device on the first timing error.
// Never send test traffic, change the route, or log the peer address.
void snow_check_route(const struct sockaddr *peer) {
    nw_endpoint_t endpoint = nw_endpoint_create_address(peer);
    nw_parameters_t params = nw_parameters_create_secure_udp(
        NW_PARAMETERS_DISABLE_PROTOCOL, NW_PARAMETERS_DEFAULT_CONFIGURATION);
    nw_connection_t connection = nw_connection_create(endpoint,params);
    nw_release(params);
    nw_release(endpoint);
    if (!connection) return;
    dispatch_queue_t q = dispatch_get_global_queue(QOS_CLASS_UTILITY,0);
    nw_connection_set_queue(connection,q);
    nw_connection_set_state_changed_handler(connection, ^(nw_connection_state_t state,nw_error_t error) {
        if (state != nw_connection_state_waiting && state != nw_connection_state_failed &&
            state != nw_connection_state_ready) return;
        nw_path_t path = nw_connection_copy_current_path(connection);
        int reason = path ? (int)nw_path_get_unsatisfied_reason(path) : -1;
        fprintf(stderr,"SnowAir: UDP path %s, state=%d reason=%d error=%d\n",
            reason == nw_path_unsatisfied_reason_local_network_denied ? "localNetworkDenied" :
            state == nw_connection_state_ready ? "ready" : "unavailable",
            (int)state, reason, error ? nw_error_get_error_code(error) : 0);
        if (path) nw_release(path);
    });
    nw_connection_start(connection);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC),q,^{
        nw_connection_cancel(connection);
        nw_release(connection);
    });
}
