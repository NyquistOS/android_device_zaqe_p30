/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Driver commands of wpa_supplicant for the mac80211 driver of the P30 on
 * the Android Common Kernel (BOARD_WPA_SUPPLICANT_PRIVATE_LIB).
 *
 * The supplicant's AIDL service turns a few framework calls into Android
 * driver commands, which vendor drivers take as private ioctls. mt76 has
 * none: what each command asks for is either done here over the standard
 * interfaces or already handled by mac80211 and the CONNSYS firmware, and
 * every other command is refused.
 */

#include "includes.h"

#include <net/if.h>

#include "common.h"
#include "driver_nl80211.h"
#include "linux_ioctl.h"

static int reply(char *buf, size_t buf_len, const char *fmt, ...)
{
	va_list ap;
	int len;

	va_start(ap, fmt);
	len = vsnprintf(buf, buf_len, fmt, ap);
	va_end(ap);
	if (len < 0 || (size_t)len >= buf_len)
		return -1;
	return len;
}

int wpa_driver_nl80211_driver_cmd(void *priv, char *cmd, char *buf,
				  size_t buf_len)
{
	struct i802_bss *bss = priv;
	struct wpa_driver_nl80211_data *drv = bss->drv;

	wpa_printf(MSG_DEBUG, "%s: driver command %s", bss->ifname, cmd);

	/* The interface's own address, which MAC randomization changes. */
	if (os_strcasecmp(cmd, "MACADDR") == 0) {
		u8 addr[ETH_ALEN];

		if (linux_get_ifhwaddr(drv->global->ioctl_sock, bss->ifname,
				       addr))
			return -1;
		return reply(buf, buf_len, "Macaddr = " MACSTR "\n",
			     MAC2STR(addr));
	}

	/* The regulatory domain, which cfg80211 applies to the wiphy. */
	if (os_strncasecmp(cmd, "COUNTRY ", 8) == 0) {
		const char *alpha2 = cmd + 8;

		if (os_strlen(alpha2) != 2)
			return -1;
		return wpa_driver_nl80211_ops.set_country(priv, alpha2);
	}

	/*
	 * Multicast RX filtering: mac80211 hands the driver the multicast
	 * addresses the stack has joined, and the WMAC drops all others
	 * whether the screen is on or off. There is no separate filter to
	 * start, stop or extend.
	 */
	if (os_strcasecmp(cmd, "RXFILTER-START") == 0 ||
	    os_strcasecmp(cmd, "RXFILTER-STOP") == 0 ||
	    os_strncasecmp(cmd, "RXFILTER-ADD ", 13) == 0 ||
	    os_strncasecmp(cmd, "RXFILTER-REMOVE ", 16) == 0)
		return 0;

	/*
	 * Screen-off power mode: the station's power save is set through
	 * nl80211, whatever the screen does, and the driver has no other
	 * mode for the screen being off.
	 */
	if (os_strcasecmp(cmd, "SETSUSPENDMODE 0") == 0 ||
	    os_strcasecmp(cmd, "SETSUSPENDMODE 1") == 0)
		return 0;

	/*
	 * Bluetooth coexistence: Wi-Fi and Bluetooth share the antenna of
	 * CONNSYS, whose firmware arbitrates it between them by itself, DHCP
	 * and scans included.
	 */
	if (os_strncasecmp(cmd, "BTCOEXMODE ", 11) == 0 ||
	    os_strcasecmp(cmd, "BTCOEXSCAN-START") == 0 ||
	    os_strcasecmp(cmd, "BTCOEXSCAN-STOP") == 0)
		return 0;

	/*
	 * Miracast: the driver runs its interfaces on one channel, so a
	 * display session needs no scheduling of its own.
	 */
	if (os_strncasecmp(cmd, "MIRACAST ", 9) == 0)
		return 0;

	wpa_printf(MSG_DEBUG, "%s: driver command %s not supported",
		   bss->ifname, cmd);
	return -1;
}

/*
 * P2P GO power save. mac80211 builds the beacons and probe responses of a
 * group owner with the WPS and P2P elements wpa_supplicant gives it through
 * nl80211, so there are no separate elements to set. The driver does not
 * schedule notices of absence or opportunistic power save.
 */
int wpa_driver_set_p2p_noa(void *priv, u8 count, int start, int duration)
{
	return -1;
}

int wpa_driver_get_p2p_noa(void *priv, u8 *buf, size_t len)
{
	/* No NoA schedule, so no NoA attribute. */
	return 0;
}

int wpa_driver_set_p2p_ps(void *priv, int legacy_ps, int opp_ps, int ctwindow)
{
	return -1;
}

int wpa_driver_set_ap_wps_p2p_ie(void *priv, const struct wpabuf *beacon,
				 const struct wpabuf *proberesp,
				 const struct wpabuf *assocresp)
{
	return 0;
}
