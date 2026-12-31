#pragma once

/*
 * DHCPv4 client (RFC 2131): DISCOVER -> OFFER -> REQUEST -> ACK.
 * On success the lease (address, mask, gateway, DNS, lease time) is
 * applied to net_config and 0 is returned. When no server answers,
 * -1 is returned and the current configuration is kept unchanged.
 * There is no renewal timer; run it again to re-lease.
 */
int net_dhcp_lease(void);
