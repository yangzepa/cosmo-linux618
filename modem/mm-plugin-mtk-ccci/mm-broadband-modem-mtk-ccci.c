/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 Wiktor Bryk <contact@itsvic.dev> */
/* Cosmo Communicator (MT6771) changes: Copyright (C) 2026 Zepa Yang */

#include <config.h>

#include <string.h>
#include <stdio.h>

#include "ModemManager.h"
#include "mm-log-object.h"
#include "mm-errors-types.h"
#include "mm-modem-helpers.h"
#include "mm-base-modem-at.h"
#include "mm-iface-modem.h"
#include "mm-iface-modem-3gpp.h"
#include "mm-iface-modem-messaging.h"
#include "mm-iface-modem-voice.h"
#include "mm-broadband-modem-mtk-ccci.h"
#include "mm-bearer-mtk-ccci.h"

static void iface_modem_init           (MMIfaceModemInterface          *iface);
static void iface_modem_3gpp_init      (MMIfaceModem3gppInterface      *iface);
static void iface_modem_messaging_init (MMIfaceModemMessagingInterface *iface);

static MMIfaceModemInterface          *iface_modem_parent;
static MMIfaceModem3gppInterface      *iface_modem_3gpp_parent;
static MMIfaceModemMessagingInterface *iface_modem_messaging_parent;

struct _MMBroadbandModemMtkCcciPrivate {
    GRegex *vendor_urc_regex;
    GRegex *eif_regex;
    GRegex *epdn_regex;
    GRegex *eimspdn_regex;
    GRegex *eimspdis_regex;
    GRegex *eaic_regex;
    GRegex *ecpi_regex;
    gint ims_ifid;              /* +EIF interface id of the IMS PDN, -1: none */
    gboolean sim_powered;
    MMBearerProperties *initial_eps_settings;   /* last settings written with +EIAAPN */
};

G_DEFINE_TYPE_EXTENDED (MMBroadbandModemMtkCcci, mm_broadband_modem_mtk_ccci, MM_TYPE_BROADBAND_MODEM, 0,
                        G_ADD_PRIVATE (MMBroadbandModemMtkCcci)
                        G_IMPLEMENT_INTERFACE (MM_TYPE_IFACE_MODEM,      iface_modem_init)
                        G_IMPLEMENT_INTERFACE (MM_TYPE_IFACE_MODEM_3GPP, iface_modem_3gpp_init)
                        G_IMPLEMENT_INTERFACE (MM_TYPE_IFACE_MODEM_MESSAGING, iface_modem_messaging_init))

static MMBaseBearer *
modem_create_bearer_finish (MMIfaceModem  *self,
                            GAsyncResult  *res,
                            GError       **error)
{
    return g_task_propagate_pointer (G_TASK (res), error);
}

static void
bearer_new_ready (GObject      *source,
                  GAsyncResult *res,
                  GTask        *task)
{
    MMBaseBearer *bearer;
    GError       *error = NULL;

    bearer = mm_bearer_mtk_ccci_new_finish (res, &error);
    if (!bearer)
        g_task_return_error (task, error);
    else
        g_task_return_pointer (task, bearer, g_object_unref);
    g_object_unref (task);
}

static void
modem_create_bearer (MMIfaceModem        *self,
                     MMBearerProperties  *properties,
                     GAsyncReadyCallback  callback,
                     gpointer             user_data)
{
    mm_bearer_mtk_ccci_new (MM_BROADBAND_MODEM (self),
                            properties,
                            NULL,
                            (GAsyncReadyCallback)bearer_new_ready,
                            g_task_new (self, NULL, callback, user_data));
}

static MMModemCapability
load_current_capabilities_finish (MMIfaceModem  *self,
                                  GAsyncResult  *res,
                                  GError       **error)
{
    GError *inner_error = NULL;
    gssize  value;

    value = g_task_propagate_int (G_TASK (res), &inner_error);
    if (inner_error) {
        g_propagate_error (error, inner_error);
        return MM_MODEM_CAPABILITY_NONE;
    }
    return (MMModemCapability)value;
}

static void
load_current_capabilities (MMIfaceModem        *self,
                           GAsyncReadyCallback  callback,
                           gpointer             user_data)
{
    GTask *task;

    task = g_task_new (self, NULL, callback, user_data);
    g_task_return_int (task, MM_MODEM_CAPABILITY_GSM_UMTS | MM_MODEM_CAPABILITY_LTE);
    g_object_unref (task);
}

typedef struct {
    gint        erat_mode;
    gint        erat_pref;
    MMModemMode allowed;
    MMModemMode preferred;
} EratMode;

/* +ERAT preference 4 is "LTE preferred" on MOLY.LR12A; the stock RIL sets 6,4 */
static const EratMode erat_modes[] = {
    { 0, 0, MM_MODEM_MODE_2G,                                       MM_MODEM_MODE_NONE },
    { 1, 0, MM_MODEM_MODE_3G,                                       MM_MODEM_MODE_NONE },
    { 2, 0, MM_MODEM_MODE_2G | MM_MODEM_MODE_3G,                    MM_MODEM_MODE_NONE },
    { 2, 2, MM_MODEM_MODE_2G | MM_MODEM_MODE_3G,                    MM_MODEM_MODE_3G   },
    { 3, 0, MM_MODEM_MODE_4G,                                       MM_MODEM_MODE_NONE },
    { 4, 0, MM_MODEM_MODE_2G | MM_MODEM_MODE_4G,                    MM_MODEM_MODE_NONE },
    { 5, 0, MM_MODEM_MODE_3G | MM_MODEM_MODE_4G,                    MM_MODEM_MODE_NONE },
    { 6, 0, MM_MODEM_MODE_2G | MM_MODEM_MODE_3G | MM_MODEM_MODE_4G, MM_MODEM_MODE_NONE },
    { 6, 4, MM_MODEM_MODE_2G | MM_MODEM_MODE_3G | MM_MODEM_MODE_4G, MM_MODEM_MODE_4G   },
};

static GArray *
load_supported_modes_finish (MMIfaceModem  *self,
                             GAsyncResult  *res,
                             GError       **error)
{
    return g_task_propagate_pointer (G_TASK (res), error);
}

static void
load_supported_modes (MMIfaceModem        *self,
                      GAsyncReadyCallback  callback,
                      gpointer             user_data)
{
    GTask  *task;
    GArray *combinations;
    guint   i;

    task = g_task_new (self, NULL, callback, user_data);

    combinations = g_array_sized_new (FALSE, FALSE, sizeof (MMModemModeCombination), G_N_ELEMENTS (erat_modes));
    for (i = 0; i < G_N_ELEMENTS (erat_modes); i++) {
        MMModemModeCombination mode;

        mode.allowed = erat_modes[i].allowed;
        mode.preferred = erat_modes[i].preferred;
        g_array_append_val (combinations, mode);
    }

    g_task_return_pointer (task, combinations, (GDestroyNotify)g_array_unref);
    g_object_unref (task);
}

static gboolean
load_current_modes_finish (MMIfaceModem  *self,
                           GAsyncResult  *res,
                           MMModemMode   *allowed,
                           MMModemMode   *preferred,
                           GError       **error)
{
    g_autoptr(GRegex)      r = NULL;
    g_autoptr(GMatchInfo)  match_info = NULL;
    const gchar           *response;
    gint                   erat_mode = -1;
    gint                   erat_pref = -1;

    response = mm_base_modem_at_command_finish (MM_BASE_MODEM (self), res, error);
    if (!response)
        return FALSE;

    r = g_regex_new ("\\+ERAT:\\s*\\d+,\\s*\\d+,\\s*(\\d+),\\s*(\\d+)", G_REGEX_RAW, 0, NULL);
    g_assert (r != NULL);

    if (!g_regex_match (r, response, 0, &match_info) ||
        !mm_get_int_from_match_info (match_info, 1, &erat_mode) ||
        !mm_get_int_from_match_info (match_info, 2, &erat_pref)) {
        g_set_error (error, MM_CORE_ERROR, MM_CORE_ERROR_FAILED,
                     "Couldn't parse +ERAT response: '%s'", response);
        return FALSE;
    }

    switch (erat_mode) {
    case 0: *allowed = MM_MODEM_MODE_2G; break;
    case 1: *allowed = MM_MODEM_MODE_3G; break;
    case 2: *allowed = MM_MODEM_MODE_2G | MM_MODEM_MODE_3G; break;
    case 3: *allowed = MM_MODEM_MODE_4G; break;
    case 4: *allowed = MM_MODEM_MODE_2G | MM_MODEM_MODE_4G; break;
    case 5: *allowed = MM_MODEM_MODE_3G | MM_MODEM_MODE_4G; break;
    case 6: *allowed = MM_MODEM_MODE_2G | MM_MODEM_MODE_3G | MM_MODEM_MODE_4G; break;
    default:
        g_set_error (error, MM_CORE_ERROR, MM_CORE_ERROR_FAILED,
                     "Unknown +ERAT mode: %d", erat_mode);
        return FALSE;
    }

    switch (erat_pref) {
    case 0: *preferred = MM_MODEM_MODE_NONE; break;
    case 1: *preferred = MM_MODEM_MODE_2G; break;
    case 2: *preferred = MM_MODEM_MODE_3G; break;
    case 3:
    case 4: *preferred = MM_MODEM_MODE_4G; break;
    default:
        g_set_error (error, MM_CORE_ERROR, MM_CORE_ERROR_FAILED,
                     "Unknown +ERAT preference: %d", erat_pref);
        return FALSE;
    }

    return TRUE;
}

static void
load_current_modes (MMIfaceModem        *self,
                    GAsyncReadyCallback  callback,
                    gpointer             user_data)
{
    mm_base_modem_at_command (MM_BASE_MODEM (self),
                              "+ERAT?",
                              5,
                              FALSE,
                              callback,
                              user_data);
}

static gboolean
set_current_modes_finish (MMIfaceModem  *self,
                          GAsyncResult  *res,
                          GError       **error)
{
    return g_task_propagate_boolean (G_TASK (res), error);
}

static void
erat_set_ready (MMBaseModem  *self,
                GAsyncResult *res,
                GTask        *task)
{
    GError *error = NULL;

    if (!mm_base_modem_at_command_finish (self, res, &error))
        g_task_return_error (task, error);
    else
        g_task_return_boolean (task, TRUE);
    g_object_unref (task);
}

static void
set_current_modes (MMIfaceModem        *self,
                   MMModemMode          allowed,
                   MMModemMode          preferred,
                   GAsyncReadyCallback  callback,
                   gpointer             user_data)
{
    GTask            *task;
    g_autofree gchar *command = NULL;
    guint             i;

    task = g_task_new (self, NULL, callback, user_data);

    for (i = 0; i < G_N_ELEMENTS (erat_modes); i++) {
        if (erat_modes[i].allowed == allowed && erat_modes[i].preferred == preferred)
            break;
    }

    if (i == G_N_ELEMENTS (erat_modes)) {
        g_autofree gchar *allowed_str = NULL;
        g_autofree gchar *preferred_str = NULL;

        allowed_str = mm_modem_mode_build_string_from_mask (allowed);
        preferred_str = mm_modem_mode_build_string_from_mask (preferred);
        g_task_return_new_error (task, MM_CORE_ERROR, MM_CORE_ERROR_UNSUPPORTED,
                                 "Requested mode (allowed: '%s', preferred: '%s') not supported by the modem",
                                 allowed_str, preferred_str);
        g_object_unref (task);
        return;
    }

    command = g_strdup_printf ("+ERAT=%d,%d", erat_modes[i].erat_mode, erat_modes[i].erat_pref);
    mm_base_modem_at_command (MM_BASE_MODEM (self),
                              command,
                              30,
                              FALSE,
                              (GAsyncReadyCallback)erat_set_ready,
                              task);
}

/* The SIM is off at power-up; the stock RIL turns it on with +EFUN=0. */

static MMModemLock
load_unlock_required_finish (MMIfaceModem  *self,
                             GAsyncResult  *res,
                             GError       **error)
{
    GError *inner_error = NULL;
    gssize  value;

    value = g_task_propagate_int (G_TASK (res), &inner_error);
    if (inner_error) {
        g_propagate_error (error, inner_error);
        return MM_MODEM_LOCK_UNKNOWN;
    }
    return (MMModemLock) value;
}

static void
parent_load_unlock_required_ready (MMIfaceModem *self,
                                   GAsyncResult *res,
                                   GTask        *task)
{
    GError      *error = NULL;
    MMModemLock  lock;

    lock = iface_modem_parent->load_unlock_required_finish (self, res, &error);
    if (error)
        g_task_return_error (task, error);
    else
        g_task_return_int (task, lock);
    g_object_unref (task);
}

static void
run_parent_load_unlock_required (GTask *task)
{
    MMIfaceModem *self = g_task_get_source_object (task);

    iface_modem_parent->load_unlock_required (self,
                                              GPOINTER_TO_UINT (g_task_get_task_data (task)),
                                              g_task_get_cancellable (task),
                                              (GAsyncReadyCallback) parent_load_unlock_required_ready,
                                              task);
}

static gboolean
sim_settle_cb (GTask *task)
{
    run_parent_load_unlock_required (task);
    return G_SOURCE_REMOVE;
}

static MMBaseModemAtResponseProcessorResult
response_processor_warn_and_continue (MMBaseModem   *self,
                                      gpointer       none,
                                      const gchar   *command,
                                      const gchar   *response,
                                      gboolean       last_command,
                                      const GError  *error,
                                      GVariant     **result,
                                      GError       **result_error);

static const MMBaseModemAtCommand sim_power_sequence[] = {
    { "+EBOOT=0", 5, FALSE, response_processor_warn_and_continue },
    { "+EFUN=0",  10, FALSE, response_processor_warn_and_continue },
    { NULL }
};

static void
sim_power_ready (MMBaseModem  *self,
                 GAsyncResult *res,
                 GTask        *task)
{
    mm_base_modem_at_sequence_finish (self, res, NULL, NULL);
    MM_BROADBAND_MODEM_MTK_CCCI (self)->priv->sim_powered = TRUE;
    g_timeout_add_seconds (3, (GSourceFunc) sim_settle_cb, task);
}

static void
sim_state_ready (MMBaseModem  *self,
                 GAsyncResult *res,
                 GTask        *task)
{
    const gchar *response;

    response = mm_base_modem_at_command_finish (self, res, NULL);
    if (response && (strstr (response, "READY") || strstr (response, "SIM PIN") ||
                     strstr (response, "SIM PUK"))) {
        mm_obj_dbg (self, "(mtk-ccci) SIM already on: no +EFUN=0");
        MM_BROADBAND_MODEM_MTK_CCCI (self)->priv->sim_powered = TRUE;
        run_parent_load_unlock_required (task);
        return;
    }
    mm_base_modem_at_sequence (self,
                               sim_power_sequence,
                               NULL, NULL,
                               (GAsyncReadyCallback) sim_power_ready,
                               task);
}

static void
load_unlock_required (MMIfaceModem        *self,
                      gboolean             last_attempt,
                      GCancellable        *cancellable,
                      GAsyncReadyCallback  callback,
                      gpointer             user_data)
{
    GTask *task;

    task = g_task_new (self, cancellable, callback, user_data);
    g_task_set_task_data (task, GUINT_TO_POINTER (last_attempt), NULL);

    if (MM_BROADBAND_MODEM_MTK_CCCI (self)->priv->sim_powered) {
        run_parent_load_unlock_required (task);
        return;
    }
    /* Only a modem fresh from power-up needs the SIM switched on. When
     * ModemManager probes a modem that is already running (cosmo-lte sets
     * CFUN=4 before starting it, and MM re-probes every modem after a system
     * resume while the modem stays up), +EBOOT=0/+EFUN=0 shake the radio:
     * registration fails and the modem may throw an exception (2026-12-01).
     * So ask the SIM first. */
    mm_base_modem_at_command (MM_BASE_MODEM (self),
                              "+CPIN?",
                              5,
                              FALSE,
                              (GAsyncReadyCallback) sim_state_ready,
                              task);
}

static MMBaseModemAtResponseProcessorResult
response_processor_warn_and_continue (MMBaseModem   *self,
                                      gpointer       none,
                                      const gchar   *command,
                                      const gchar   *response,
                                      gboolean       last_command,
                                      const GError  *error,
                                      GVariant     **result,
                                      GError       **result_error)
{
    if (error)
        mm_obj_warn (self, "data setup command '%s' failed: %s", command, error->message);
    *result = NULL;
    *result_error = NULL;
    return MM_BASE_MODEM_AT_RESPONSE_PROCESSOR_RESULT_CONTINUE;
}

/* Same order as the stock RIL; without them the PDN does not carry data */
static const MMBaseModemAtCommand data_setup_sequence[] = {
    { "+EIFCONFIG=3", 5, FALSE, response_processor_warn_and_continue },
    { "+EIAREG=1",    5, FALSE, response_processor_warn_and_continue },
    { "+EDALLOW=1",   5, FALSE, response_processor_warn_and_continue },
    { NULL }
};

static gboolean
modem_3gpp_enable_unsolicited_events_finish (MMIfaceModem3gpp  *self,
                                             GAsyncResult      *res,
                                             GError           **error)
{
    return g_task_propagate_boolean (G_TASK (res), error);
}

static void
data_setup_ready (MMBaseModem  *self,
                  GAsyncResult *res,
                  GTask        *task)
{
    GError *error = NULL;

    mm_base_modem_at_sequence_finish (self, res, NULL, &error);
    if (error)
        g_task_return_error (task, error);
    else
        g_task_return_boolean (task, TRUE);
    g_object_unref (task);
}

static void
parent_enable_unsolicited_events_ready (MMIfaceModem3gpp *self,
                                        GAsyncResult     *res,
                                        GTask            *task)
{
    g_autoptr(GError) error = NULL;

    if (!iface_modem_3gpp_parent->enable_unsolicited_events_finish (self, res, &error))
        mm_obj_dbg (self, "enabling generic unsolicited events failed: %s", error->message);

    mm_base_modem_at_sequence (MM_BASE_MODEM (self),
                               data_setup_sequence,
                               NULL,
                               NULL,
                               (GAsyncReadyCallback)data_setup_ready,
                               task);
}

static void
modem_3gpp_enable_unsolicited_events (MMIfaceModem3gpp    *self,
                                      GAsyncReadyCallback  callback,
                                      gpointer             user_data)
{
    iface_modem_3gpp_parent->enable_unsolicited_events (
        self,
        (GAsyncReadyCallback)parent_enable_unsolicited_events_ready,
        g_task_new (self, NULL, callback, user_data));
}

/* Initial EPS bearer (attach APN) with +EIAAPN. MM puts the modem in low
 * power (+CFUN=4) before the update and restores the previous state after. */

static MMBearerProperties *
modem_3gpp_load_initial_eps_bearer_settings_finish (MMIfaceModem3gpp  *self,
                                                    GAsyncResult      *res,
                                                    GError           **error)
{
    return g_task_propagate_pointer (G_TASK (res), error);
}

static void
eiaapn_query_ready (MMBaseModem  *_self,
                    GAsyncResult *res,
                    GTask        *task)
{
    MMBroadbandModemMtkCcci *self = MM_BROADBAND_MODEM_MTK_CCCI (_self);
    g_autoptr(GRegex)        r = NULL;
    g_autoptr(GMatchInfo)    match_info = NULL;
    g_autofree gchar        *apn = NULL;
    const gchar             *response;
    const gchar             *cached_apn;
    MMBearerProperties      *properties;
    GError                  *error = NULL;

    response = mm_base_modem_at_command_finish (_self, res, &error);
    if (!response) {
        g_task_return_error (task, error);
        g_object_unref (task);
        return;
    }

    /* +EIAAPN? is not supported (+CME ERROR: 100); the attach APN shows up
     * as context 0 of +CGDCONT?, e.g. +CGDCONT: 0,"IPV4V6","lte.ktfwing.com",... */
    r = g_regex_new ("\\+CGDCONT:\\s*0\\s*,\\s*\"[^\"]*\"\\s*,\\s*\"([^\"]*)\"", G_REGEX_RAW, 0, NULL);
    g_assert (r != NULL);
    if (!g_regex_match (r, response, 0, &match_info) || !(apn = g_match_info_fetch (match_info, 1))) {
        g_task_return_new_error (task, MM_CORE_ERROR, MM_CORE_ERROR_FAILED,
                                 "Couldn't find context 0 in +CGDCONT response: '%s'", response);
        g_object_unref (task);
        return;
    }
    g_strstrip (apn);

    /* Report what was set if the APN matches, so that the reload after an
     * update compares equal for the fields context 0 does not show */
    cached_apn = self->priv->initial_eps_settings ? mm_bearer_properties_get_apn (self->priv->initial_eps_settings) : NULL;
    if (cached_apn && g_ascii_strcasecmp (cached_apn, apn) == 0)
        properties = g_object_ref (self->priv->initial_eps_settings);
    else {
        properties = mm_bearer_properties_new ();
        mm_bearer_properties_set_apn (properties, apn);
    }

    g_task_return_pointer (task, properties, g_object_unref);
    g_object_unref (task);
}

static void
modem_3gpp_load_initial_eps_bearer_settings (MMIfaceModem3gpp    *self,
                                             GAsyncReadyCallback  callback,
                                             gpointer             user_data)
{
    mm_base_modem_at_command (MM_BASE_MODEM (self),
                              "+CGDCONT?",
                              5,
                              FALSE,
                              (GAsyncReadyCallback)eiaapn_query_ready,
                              g_task_new (self, NULL, callback, user_data));
}

static gboolean
modem_3gpp_set_initial_eps_bearer_settings_finish (MMIfaceModem3gpp  *self,
                                                   GAsyncResult      *res,
                                                   GError           **error)
{
    return g_task_propagate_boolean (G_TASK (res), error);
}

static void
eiaapn_set_ready (MMBaseModem  *_self,
                  GAsyncResult *res,
                  GTask        *task)
{
    MMBroadbandModemMtkCcci *self = MM_BROADBAND_MODEM_MTK_CCCI (_self);
    GError                  *error = NULL;

    if (!mm_base_modem_at_command_finish (_self, res, &error))
        g_task_return_error (task, error);
    else {
        g_set_object (&self->priv->initial_eps_settings, g_task_get_task_data (task));
        g_task_return_boolean (task, TRUE);
    }
    g_object_unref (task);
}

static void
modem_3gpp_set_initial_eps_bearer_settings (MMIfaceModem3gpp    *self,
                                            MMBearerProperties  *properties,
                                            GAsyncReadyCallback  callback,
                                            gpointer             user_data)
{
    GTask            *task;
    g_autofree gchar *apn = NULL;
    g_autofree gchar *command = NULL;

    task = g_task_new (self, NULL, callback, user_data);
    g_task_set_task_data (task, g_object_ref (properties), g_object_unref);

    /* Only the APN is used; IP type and authentication are not set */
    apn = mm_at_quote_string (mm_bearer_properties_get_apn (properties));
    command = g_strdup_printf ("+EIAAPN=%s,0", apn);
    mm_base_modem_at_command (MM_BASE_MODEM (self),
                              command,
                              10,
                              FALSE,
                              (GAsyncReadyCallback)eiaapn_set_ready,
                              task);
}

/*
 * IMS (VoLTE). The SIP stack is the vendor's (volte_imsm_93, volte_imcb,
 * volte_stack, volte_ua in a chroot, started by cosmo-lte); the stock RIL's
 * part on the AT channel is small and done here:
 *
 *   +EIF: <ifid>, ifup, <type>, <address>   for the IMS PDN (it comes with
 *       the attach, nobody asked for it): configure the net device the
 *       vendor stack expects (ccmni<ifid % 100>) and confirm with
 *       +EIF=<ifid>,"ifst","up",<type>
 *   +EIMSPDN: "notify", <a>, ...            -> +EIMSPDN= "confirm", <a>, 0
 *   +EIMSPDIS:<tid>,1,<type>,"ccmniN"       -> +EIMSPDIS= <tid>, <type>, 0
 *   +EAIC: <call>,"<number>",<type>,<mode>,<seq>,...   (incoming call asks
 *       for approval; without it there is no ringing) -> +EAIC=0,<call>,<seq>
 *
 * All of it only while cosmo-lte has set IMS up (flag file).
 */
#define IMS_FLAG   "/run/cosmo-ims/enabled"
#define IMS_HELPER "/usr/local/sbin/cosmo-ims-if"

static gboolean
ims_enabled (void)
{
    return g_file_test (IMS_FLAG, G_FILE_TEST_EXISTS);
}

static void
ims_send (MMBroadbandModemMtkCcci *self,
          gchar                   *command)   /* taken */
{
    mm_obj_msg (self, "(mtk-ccci) IMS: sending %s", command);
    mm_base_modem_at_command (MM_BASE_MODEM (self), command, 10, FALSE, NULL, NULL);
    g_free (command);
}

static void
ims_helper (MMBroadbandModemMtkCcci *self,
            const gchar             *action,
            guint                    index,
            const gchar             *type,
            const gchar             *address)
{
    g_autofree gchar  *idx = g_strdup_printf ("%u", index);
    const gchar       *argv[] = { IMS_HELPER, action, idx, type, address, NULL };
    g_autoptr(GError)  error = NULL;
    gint               status = 0;

    if (!g_spawn_sync (NULL, (gchar **)argv, NULL, G_SPAWN_STDOUT_TO_DEV_NULL, NULL, NULL,
                       NULL, NULL, &status, &error))
        mm_obj_warn (self, "(mtk-ccci) IMS: cannot run %s: %s", IMS_HELPER, error->message);
    else if (status != 0)
        mm_obj_warn (self, "(mtk-ccci) IMS: %s %s %s failed (%d)", IMS_HELPER, action, idx, status);
}

/* str: the text after "+EIF:". connecting: a data bearer waits for its own
 * ifup right now. Returns TRUE when the line was about the IMS PDN. */
gboolean
mm_broadband_modem_mtk_ccci_ims_eif (MMBroadbandModemMtkCcci *self,
                                     const gchar             *str,
                                     gboolean                 connecting)
{
    g_auto(GStrv) fields = NULL;
    guint         n, i;
    gint          ifid;

    if (!str)
        return FALSE;
    fields = g_strsplit (str, ",", -1);
    n = g_strv_length (fields);
    for (i = 0; i < n; i++)
        g_strstrip (fields[i]);
    if (n < 2 || !mm_get_int_from_str (fields[0], &ifid))
        return FALSE;

    if (g_str_equal (fields[1], "ifup")) {
        if (!ims_enabled () || n < 4 || (connecting && ifid != self->priv->ims_ifid))
            return FALSE;
        mm_obj_msg (self, "(mtk-ccci) IMS: PDN interface %d up", ifid);
        self->priv->ims_ifid = ifid;
        ims_helper (self, "up", (guint)ifid % 100, fields[2], fields[3]);
        ims_send (self, g_strdup_printf ("+EIF=%d,\"ifst\",\"up\",%s", ifid, fields[2]));
        return TRUE;
    }
    if (ifid != self->priv->ims_ifid) {
        /* An interface nobody owns going down, e.g. the PDN an earlier
         * ModemManager left active and the bearer has just deactivated. It
         * must be confirmed like any other, with the type the modem gave,
         * or the modem keeps its interface index. */
        if (g_str_equal (fields[1], "ifdown")) {
            mm_obj_msg (self, "(mtk-ccci) interface %d down (not ours): confirming", ifid);
            ims_send (self, g_strdup_printf ("+EIF=%d,\"ifst\",\"down\",%s", ifid,
                                             (n >= 3 && fields[2][0]) ? fields[2] : "0"));
            return TRUE;
        }
        return FALSE;
    }
    if (g_str_equal (fields[1], "ifdown")) {
        mm_obj_msg (self, "(mtk-ccci) IMS: PDN interface %d down", ifid);
        ims_helper (self, "down", (guint)ifid % 100, "0", "");
        self->priv->ims_ifid = -1;
    }
    return TRUE;
}

static void
modem_eif_received (MMPortSerialAt          *port,
                    GMatchInfo              *match_info,
                    MMBroadbandModemMtkCcci *self)
{
    g_autofree gchar *str = g_match_info_fetch (match_info, 1);

    mm_broadband_modem_mtk_ccci_ims_eif (self, str, FALSE);
}

/* The +EIF handler slot is shared with the data bearer (same pattern): the
 * bearer hands it back with this when it stops listening. */
void
mm_broadband_modem_mtk_ccci_restore_eif_handler (MMBroadbandModemMtkCcci *self,
                                                 MMPortSerialAt          *port)
{
    mm_port_serial_at_add_unsolicited_msg_handler (port, self->priv->eif_regex,
                                                   (MMPortSerialAtUnsolicitedMsgFn)modem_eif_received,
                                                   self, NULL);
}

static void
eimspdn_received (MMPortSerialAt          *port,
                  GMatchInfo              *match_info,
                  MMBroadbandModemMtkCcci *self)
{
    g_autofree gchar *str = g_match_info_fetch (match_info, 1);
    guint             a;

    /* other +EIMSPDN lines are only swallowed */
    if (str && sscanf (str, " \"notify\" , %u", &a) == 1 && ims_enabled ())
        ims_send (self, g_strdup_printf ("+EIMSPDN= \"confirm\", %u, 0", a));
}

static void
eimspdis_received (MMPortSerialAt          *port,
                   GMatchInfo              *match_info,
                   MMBroadbandModemMtkCcci *self)
{
    g_autofree gchar *str = g_match_info_fetch (match_info, 1);
    guint             tid, one, type;

    if (str && sscanf (str, " %u , %u , %u", &tid, &one, &type) == 3 && one == 1 && ims_enabled ())
        ims_send (self, g_strdup_printf ("+EIMSPDIS= %u, %u, 0", tid, type));
}

static void
eaic_received (MMPortSerialAt          *port,
               GMatchInfo              *match_info,
               MMBroadbandModemMtkCcci *self)
{
    g_autofree gchar *str = g_match_info_fetch (match_info, 1);
    g_auto(GStrv)     fields = NULL;
    guint             call, seq;

    if (!str || !ims_enabled ())
        return;
    fields = g_strsplit (str, ",", -1);
    if (g_strv_length (fields) >= 5 &&
        mm_get_uint_from_str (g_strstrip (fields[0]), &call) &&
        mm_get_uint_from_str (g_strstrip (fields[4]), &seq))
        ims_send (self, g_strdup_printf ("+EAIC=0,%u,%u", call, seq));
}

/*
 * +ECPI: <call>,<msg>,<ibt>,<tch>,<dir>,<mode>,"<number>",<type>,...
 * Call progress. ModemManager learns two things from it that it does not
 * get otherwise on an IMS call: the caller's number (there is no +CLIP, and
 * +CLCC answers an error while the call rings), and the end of a call the
 * other side hung up (no NO CARRIER comes; the call stayed "active" and the
 * speech path open, 2026-12-07). msg 0 = incoming call set up, 133 =
 * disconnected. Every other line is only swallowed, as before.
 */
static void
ecpi_received (MMPortSerialAt          *port,
               GMatchInfo              *match_info,
               MMBroadbandModemMtkCcci *self)
{
    g_autofree gchar *str = g_match_info_fetch (match_info, 1);
    g_auto(GStrv)     fields = NULL;
    guint             n, msg, dir;

    if (!str)
        return;
    fields = g_strsplit (str, ",", -1);
    n = g_strv_length (fields);
    if (n < 2 || !mm_get_uint_from_str (g_strstrip (fields[1]), &msg))
        return;

    if (msg == 133) {
        mm_obj_msg (self, "(mtk-ccci) call ended (+ECPI 133)");
        mm_iface_modem_voice_report_all_calls (MM_IFACE_MODEM_VOICE (self), NULL);
        return;
    }
    /* Outgoing call: +CLCC answers an error during an IMS call, so the
     * list polling never moves the call out of "dialing" (2026-12-07).
     * msg 2 = the other side rings, 6 = connected. The report only updates
     * a call ModemManager already has (matched by number). */
    if ((msg == 2 || msg == 6) && n >= 7 && mm_get_uint_from_str (g_strstrip (fields[4]), &dir) && dir == 0) {
        MMCallInfo info = { 0 };

        g_strstrip (fields[6]);
        mm_strip_quotes (fields[6]);
        if (!fields[6][0])
            return;
        info.index = 0;
        info.direction = MM_CALL_DIRECTION_OUTGOING;
        info.state = (msg == 2) ? MM_CALL_STATE_RINGING_OUT : MM_CALL_STATE_ACTIVE;
        info.number = fields[6];
        mm_iface_modem_voice_report_call (MM_IFACE_MODEM_VOICE (self), &info);
        return;
    }
    if (msg == 0 && n >= 7 && mm_get_uint_from_str (g_strstrip (fields[4]), &dir) && dir == 1) {
        MMCallInfo info = { 0 };

        g_strstrip (fields[6]);
        mm_strip_quotes (fields[6]);
        if (!fields[6][0])
            return;
        info.index = 0;
        info.direction = MM_CALL_DIRECTION_INCOMING;
        info.state = MM_CALL_STATE_RINGING_IN;
        info.number = fields[6];
        mm_iface_modem_voice_report_call (MM_IFACE_MODEM_VOICE (self), &info);
    }
}

static void
setup_ports (MMBroadbandModem *_self)
{
    MMBroadbandModemMtkCcci *self = MM_BROADBAND_MODEM_MTK_CCCI (_self);
    MMPortSerialAt          *ports[2];
    guint                    i;

    MM_BROADBAND_MODEM_CLASS (mm_broadband_modem_mtk_ccci_parent_class)->setup_ports (_self);

    ports[0] = mm_base_modem_peek_port_primary (MM_BASE_MODEM (self));
    ports[1] = mm_base_modem_peek_port_secondary (MM_BASE_MODEM (self));

    for (i = 0; i < G_N_ELEMENTS (ports); i++) {
        if (!ports[i])
            continue;
        /* the answering handlers first: the catch-all below would eat their lines */
        mm_port_serial_at_add_unsolicited_msg_handler (ports[i], self->priv->eimspdn_regex,
                                                       (MMPortSerialAtUnsolicitedMsgFn)eimspdn_received, self, NULL);
        mm_port_serial_at_add_unsolicited_msg_handler (ports[i], self->priv->eimspdis_regex,
                                                       (MMPortSerialAtUnsolicitedMsgFn)eimspdis_received, self, NULL);
        mm_port_serial_at_add_unsolicited_msg_handler (ports[i], self->priv->eaic_regex,
                                                       (MMPortSerialAtUnsolicitedMsgFn)eaic_received, self, NULL);
        mm_port_serial_at_add_unsolicited_msg_handler (ports[i], self->priv->ecpi_regex,
                                                       (MMPortSerialAtUnsolicitedMsgFn)ecpi_received, self, NULL);
        mm_port_serial_at_add_unsolicited_msg_handler (ports[i], self->priv->vendor_urc_regex, NULL, NULL, NULL);
        mm_broadband_modem_mtk_ccci_restore_eif_handler (self, ports[i]);
        mm_port_serial_at_add_unsolicited_msg_handler (ports[i], self->priv->epdn_regex, NULL, NULL, NULL);
    }
}

MMBroadbandModemMtkCcci *
mm_broadband_modem_mtk_ccci_new (const gchar  *device,
                                 const gchar  *physdev,
                                 const gchar **drivers,
                                 const gchar  *plugin,
                                 guint16       vendor_id,
                                 guint16       product_id)
{
    return g_object_new (MM_TYPE_BROADBAND_MODEM_MTK_CCCI,
                         MM_BASE_MODEM_DEVICE,             device,
                         MM_BASE_MODEM_PHYSDEV,            physdev,
                         MM_BASE_MODEM_DRIVERS,            drivers,
                         MM_BASE_MODEM_PLUGIN,             plugin,
                         MM_BASE_MODEM_VENDOR_ID,          vendor_id,
                         MM_BASE_MODEM_PRODUCT_ID,         product_id,
                         MM_BASE_MODEM_DATA_NET_SUPPORTED, TRUE,
                         MM_BASE_MODEM_DATA_TTY_SUPPORTED, FALSE,
                         NULL);
}

static void
mm_broadband_modem_mtk_ccci_init (MMBroadbandModemMtkCcci *self)
{
    self->priv = mm_broadband_modem_mtk_ccci_get_instance_private (self);

    self->priv->vendor_urc_regex = g_regex_new ("\\r\\n\\+(?:EIND|ESIMIND|EUSIM|ECPIN|ETESTSIM|EIRAT|"
                                                "CEN1|CEN2|CNEMS1|CNEMIU|CIREPI|EDRETRY|EWIFIPDNACT|"
                                                "EAPNINFO|ECSQ|ESPEECH|EVOCD|CIREPH|"
                                                /* "+CIEV: 5, 1": the space after the comma
                                                 * defeats the generic CIEV regex, so an
                                                 * ATA right after RING got it as its reply
                                                 * and MM failed the accept while the
                                                 * network call went up (2026-12-02). */
                                                /* "+EIAREG: ME ATTACH ..." comes when the
                                                 * data bearer is set up again after a call;
                                                 * an ATA sent at that moment got it as its
                                                 * reply and MM dropped the ringing call
                                                 * (2026-12-05). */
                                                "EIAREG|"
                                                /* IMS reports nobody reads; some come as "+NAME=..." */
                                                "EIMSREGURI|EIMSREGRESP|EIMSGEO|EIREG|EIMSXUI|"
                                                "ESIPCPI|EWFC|EIRS|EIDRS|ESBPID|ESIMAPP|ESIMECC|EIMS|"
                                                "EVADSREP|CIREGU|EIMSDEREG|"
                                                "CIEV)[:=][^\\r\\n]*\\r\\n",
                                                G_REGEX_RAW | G_REGEX_OPTIMIZE, 0, NULL);
    self->priv->eif_regex = g_regex_new (MM_MTK_CCCI_EIF_URC_PATTERN,
                                         G_REGEX_RAW | G_REGEX_OPTIMIZE, 0, NULL);
    self->priv->epdn_regex = g_regex_new (MM_MTK_CCCI_EPDN_URC_PATTERN,
                                          G_REGEX_RAW | G_REGEX_OPTIMIZE, 0, NULL);
    self->priv->eimspdn_regex = g_regex_new ("\\r\\n\\+EIMSPDN:([^\\r\\n]*)\\r\\n",
                                             G_REGEX_RAW | G_REGEX_OPTIMIZE, 0, NULL);
    self->priv->eimspdis_regex = g_regex_new ("\\r\\n\\+EIMSPDIS:([^\\r\\n]*)\\r\\n",
                                              G_REGEX_RAW | G_REGEX_OPTIMIZE, 0, NULL);
    self->priv->eaic_regex = g_regex_new ("\\r\\n\\+EAIC:([^\\r\\n]*)\\r\\n",
                                          G_REGEX_RAW | G_REGEX_OPTIMIZE, 0, NULL);
    self->priv->ecpi_regex = g_regex_new ("\\r\\n\\+ECPI[:=]([^\\r\\n]*)\\r\\n",
                                          G_REGEX_RAW | G_REGEX_OPTIMIZE, 0, NULL);
    g_assert (self->priv->ecpi_regex);
    self->priv->ims_ifid = -1;
    g_assert (self->priv->eimspdn_regex && self->priv->eimspdis_regex && self->priv->eaic_regex);
    g_assert (self->priv->vendor_urc_regex);
    g_assert (self->priv->eif_regex);
    g_assert (self->priv->epdn_regex);
}

static void
finalize (GObject *object)
{
    MMBroadbandModemMtkCcci *self = MM_BROADBAND_MODEM_MTK_CCCI (object);

    g_regex_unref (self->priv->vendor_urc_regex);
    g_regex_unref (self->priv->eif_regex);
    g_regex_unref (self->priv->epdn_regex);
    g_regex_unref (self->priv->eimspdn_regex);
    g_regex_unref (self->priv->eimspdis_regex);
    g_regex_unref (self->priv->eaic_regex);
    g_regex_unref (self->priv->ecpi_regex);
    g_clear_object (&self->priv->initial_eps_settings);

    G_OBJECT_CLASS (mm_broadband_modem_mtk_ccci_parent_class)->finalize (object);
}

static void
iface_modem_init (MMIfaceModemInterface *iface)
{
    iface_modem_parent = g_type_interface_peek_parent (iface);

    iface->load_unlock_required = load_unlock_required;
    iface->load_unlock_required_finish = load_unlock_required_finish;
    iface->create_bearer = modem_create_bearer;
    iface->create_bearer_finish = modem_create_bearer_finish;
    iface->load_current_capabilities = load_current_capabilities;
    iface->load_current_capabilities_finish = load_current_capabilities_finish;
    iface->load_supported_modes = load_supported_modes;
    iface->load_supported_modes_finish = load_supported_modes_finish;
    iface->load_current_modes = load_current_modes;
    iface->load_current_modes_finish = load_current_modes_finish;
    iface->set_current_modes = set_current_modes;
    iface->set_current_modes_finish = set_current_modes_finish;
}

static void
iface_modem_3gpp_init (MMIfaceModem3gppInterface *iface)
{
    iface_modem_3gpp_parent = g_type_interface_peek_parent (iface);

    iface->enable_unsolicited_events = modem_3gpp_enable_unsolicited_events;
    iface->enable_unsolicited_events_finish = modem_3gpp_enable_unsolicited_events_finish;
    /* Initial EPS bearer settings: MM's own implementation (+CGDCONT on the
     * attach context). Overriding the load skips MM's cid support check and
     * modem_3gpp_load_initial_eps_bearer() then aborts on an assertion. The
     * attach APN is written by cosmo-lte (daemon mode) with the radio off. */
    (void) modem_3gpp_load_initial_eps_bearer_settings;
    (void) modem_3gpp_load_initial_eps_bearer_settings_finish;
    (void) modem_3gpp_set_initial_eps_bearer_settings;
    (void) modem_3gpp_set_initial_eps_bearer_settings_finish;
}

/*
 * SMS format setup. The modem comes up in SMS service 1 (+CSMS: 1), where
 * every routed +CMT/+CDS must be acknowledged with +CNMA. MM never sends
 * +CNMA, so the SMSC keeps retransmitting the first message (seen with KT
 * MMS WAP pushes) and holds back the ones queued behind it. Service 0 needs
 * no ack. Right after a cold modem boot the SMS layer is not ready yet:
 * +CSMS=0 and +CMGF=0 both answer ERROR (MM then falls back to text mode,
 * whose +CMGS the modem refuses). So retry +CSMS=0 until it is accepted,
 * then run MM's own format setup (+CMGF=0, PDU mode).
 */
#define CSMS_RETRIES      15
#define CSMS_RETRY_SECS   2

typedef struct {
    guint tries;
} SmsFormatContext;

static void csms_try (GTask *task);

static gboolean
messaging_setup_sms_format_finish (MMIfaceModemMessaging  *self,
                                   GAsyncResult           *res,
                                   GError                **error)
{
    return g_task_propagate_boolean (G_TASK (res), error);
}

static void
parent_setup_sms_format_ready (MMIfaceModemMessaging *self,
                               GAsyncResult          *res,
                               GTask                 *task)
{
    GError *error = NULL;

    if (!iface_modem_messaging_parent->setup_sms_format_finish (self, res, &error))
        g_task_return_error (task, error);
    else
        g_task_return_boolean (task, TRUE);
    g_object_unref (task);
}

static gboolean
csms_retry_cb (GTask *task)
{
    csms_try (task);
    return G_SOURCE_REMOVE;
}

static void
csms_ready (MMBaseModem  *self,
            GAsyncResult *res,
            GTask        *task)
{
    SmsFormatContext  *ctx = g_task_get_task_data (task);
    g_autoptr(GError)  error = NULL;

    if (!mm_base_modem_at_command_finish (self, res, &error)) {
        if (++ctx->tries < CSMS_RETRIES) {
            mm_obj_dbg (self, "(mtk-ccci) +CSMS=0 failed (%s), retry %u in %u s",
                        error->message, ctx->tries, CSMS_RETRY_SECS);
            g_timeout_add_seconds (CSMS_RETRY_SECS, (GSourceFunc) csms_retry_cb, task);
            return;
        }
        mm_obj_warn (self, "(mtk-ccci) +CSMS=0 kept failing: incoming SMS/MMS may be held by the network: %s",
                     error->message);
    } else
        mm_obj_msg (self, "(mtk-ccci) SMS service 0 set (no +CNMA needed)");

    /* Call progress reports. Without them this modem keeps incoming calls
     * out of +CLCC (MM then sees "0 ongoing calls" and terminates the call
     * at every RING). The stock RIL sets the same mask. The +ECPI lines are
     * swallowed by vendor_urc_regex so they never land in a command reply. */
    mm_base_modem_at_command (MM_BASE_MODEM (self), "+ECPI=4294967295", 5, FALSE, NULL, NULL);

    iface_modem_messaging_parent->setup_sms_format (
        MM_IFACE_MODEM_MESSAGING (self),
        (GAsyncReadyCallback) parent_setup_sms_format_ready,
        task);
}

static void
csms_try (GTask *task)
{
    mm_base_modem_at_command (MM_BASE_MODEM (g_task_get_source_object (task)),
                              "+CSMS=0",
                              5,
                              FALSE,
                              (GAsyncReadyCallback) csms_ready,
                              task);
}

static void
messaging_setup_sms_format (MMIfaceModemMessaging *self,
                            GAsyncReadyCallback    callback,
                            gpointer               user_data)
{
    GTask *task;

    task = g_task_new (self, NULL, callback, user_data);
    g_task_set_task_data (task, g_new0 (SmsFormatContext, 1), g_free);
    csms_try (task);
}

static void
iface_modem_messaging_init (MMIfaceModemMessagingInterface *iface)
{
    iface_modem_messaging_parent = g_type_interface_peek_parent (iface);

    iface->setup_sms_format = messaging_setup_sms_format;
    iface->setup_sms_format_finish = messaging_setup_sms_format_finish;
}

static void
mm_broadband_modem_mtk_ccci_class_init (MMBroadbandModemMtkCcciClass *klass)
{
    GObjectClass          *object_class = G_OBJECT_CLASS (klass);
    MMBroadbandModemClass *broadband_modem_class = MM_BROADBAND_MODEM_CLASS (klass);

    object_class->finalize = finalize;
    broadband_modem_class->setup_ports = setup_ports;
}
