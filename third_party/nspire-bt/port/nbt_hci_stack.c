/* BTstack 1.8.3 leaves the two Classic discovery procedures pending across
 * HCI resets. Keep the compatibility adjustment in this library's build. */
#include <hci.c>

void nbt_gap_reset_discovery(void)
{
    hci_stack->inquiry_state = GAP_INQUIRY_STATE_IDLE;
    hci_stack->remote_name_state = GAP_REMOTE_NAME_STATE_IDLE;
}

#ifdef ENABLE_CLASSIC
/* (2026-12-05) a page of a Classic device out (a Create Connection sent, its Connection Complete still to come):
 * a Realtek controller may hold its answer to Inquiry Cancel until the page ends (DEVNOTES Nov 22 freeze3) */
int nbt_classic_page_out(void)
{
    btstack_linked_item_t *it;
    for (it = (btstack_linked_item_t *) hci_stack->connections; it; it = it->next) {
        hci_connection_t *c = (hci_connection_t *) it;
        if (c->address_type != BD_ADDR_TYPE_ACL)
            continue;
        if (c->state == SENT_CREATE_CONNECTION)
            return 1;
        if ((c->state == SEND_DISCONNECT || c->state == SENT_DISCONNECT) && c->con_handle == HCI_CON_HANDLE_INVALID)
            return 1;                       /* (a page being cancelled: freeze3's, the headphones' reconnect) */
    }
    return 0;
}
#endif

#ifdef ENABLE_LE_CENTRAL
#include "btstack_run_loop.h"

/* (2026-12-05) One LE Create Connection at a time, as the controller allows.
 *
 * hci.c sends a direct connect's LE Create Connection beside the cancel of the
 * connect still in the controller: with LE_CONNECTING_CANCEL its
 * hci_run_general_gap_le() returns false ("wait until next time") and hci_run()
 * goes on to hci_run_general_pending_commands(), which sends the connection
 * waiting in SEND_CREATE_CONNECTION. The cancel's LE Connection Complete
 * (0x02) then sets that connection to SEND_CREATE_CONNECTION again ("prepare
 * restart if still active") and a second LE Create Connection goes out. The
 * dongle refuses it (0x0C, Command Disallowed: one already runs), hci.c takes
 * the refusal for the end of the connect (LE_CONNECTING_IDLE), and the first
 * one is left running in the controller with nothing to cancel it: every later
 * LE Create Connection is refused too, the whitelist's as well, until the
 * dongle restarts. The owner's CX II on Dec 5 (3a201f3, gpsp_bt_live.txt.tns):
 * a paired 8BitDo picked at 39.886 s, "LE: connect refused by the dongle 0x0C"
 * from then on, "radio busy, try again" on the screen.
 *
 * nbt_gap_connect_le() parks the connection instead, as sent, while the
 * controller still has a connect (or its cancel) under way: hci.c's own
 * restart then sends it once, after the cancel's event. A connect the dongle
 * refused 0x0C (one of its own still running) is parked behind an LE Create
 * Connection Cancel this file sends; a cancel the controller refused, or one
 * whose event never came, lets the parked connection go (nbt_le_park_tick). */
static struct {
    uint8_t on;                     /* a connection of ours parked as sent */
    uint8_t cancel;                 /* an LE Create Connection Cancel to send for it */
    uint8_t addr_type;
    bd_addr_t addr;
    uint32_t since, cancel_at;
} park;

#define PARK_CANCEL_MS 1500u        /* a cancel whose LE Connection Complete never came */
#define PARK_IDLE_MS   200u         /* the controller idle and nothing sent for it */

static uint32_t park_now(void)
{
    return btstack_run_loop_get_time_ms();
}

static hci_connection_t *park_conn(void)
{
    hci_connection_t *conn;
    if (!park.on)
        return NULL;
    conn = hci_connection_for_bd_addr_and_type(park.addr, (bd_addr_type_t) park.addr_type);
    if (!conn || (conn->state != SEND_CREATE_CONNECTION && conn->state != SENT_CREATE_CONNECTION)) {
        park.on = park.cancel = 0;
        return NULL;
    }
    return conn;
}

/* another LE connection of BTstack's waiting or sent (not ours) */
static int other_outgoing_le(const bd_addr_t addr, bd_addr_type_t addr_type)
{
    btstack_linked_item_t *it;
    for (it = (btstack_linked_item_t *) hci_stack->connections; it; it = it->next) {
        hci_connection_t *c = (hci_connection_t *) it;
        if (!hci_is_le_connection(c) || (c->state != SEND_CREATE_CONNECTION && c->state != SENT_CREATE_CONNECTION))
            continue;
        if (c->address_type != addr_type || memcmp(c->address, addr, 6))
            return 1;
    }
    return 0;
}

static void park_send_cancel(void)
{
    if (!park.cancel || !hci_can_send_command_packet_now())
        return;
    park.cancel = 0;
    park.cancel_at = park_now();
    hci_send_cmd(&hci_le_create_connection_cancel);     /* (hci.c: LE_CONNECTING_CANCEL) */
}

static uint8_t park_connect(const bd_addr_t addr, bd_addr_type_t addr_type, int cancel)
{
    hci_connection_t *conn;
    if (hci_stack->le_connecting_request != LE_CONNECTING_IDLE || other_outgoing_le(addr, addr_type))
        return ERROR_CODE_COMMAND_DISALLOWED;
    conn = hci_connection_for_bd_addr_and_type(addr, addr_type);
    if (conn == NULL) {
        conn = create_connection_for_bd_addr_and_type(addr, addr_type, HCI_ROLE_MASTER);
        if (conn == NULL)
            return BTSTACK_MEMORY_ALLOC_FAILED;
    } else if (conn->state == RECEIVED_DISCONNECTION_COMPLETE) {
        conn->role = HCI_ROLE_MASTER;
    } else {
        return ERROR_CODE_COMMAND_DISALLOWED;
    }
    /* hci.c cancels a whitelist connect itself while its list is being changed (nbt_le_direct clears it first);
     * any other connect still in the controller is cancelled here */
    if (hci_stack->le_connecting_state == LE_CONNECTING_DIRECT ||
        (hci_stack->le_connecting_state == LE_CONNECTING_WHITELIST && !hci_whitelist_modification_pending()))
        cancel = 1;
    hci_stack->le_connecting_request = LE_CONNECTING_DIRECT;
    conn->state = SENT_CREATE_CONNECTION;   /* (parked: the cancel's event makes it SEND_CREATE_CONNECTION) */
    park.on = 1;
    park.cancel = (uint8_t) cancel;
    park.addr_type = (uint8_t) addr_type;
    memcpy(park.addr, addr, 6);
    park.since = park.cancel_at = park_now();
    park_send_cancel();
    hci_run();                              /* (a whitelist connect's cancel, when it is still to send) */
    return ERROR_CODE_SUCCESS;
}

uint8_t nbt_gap_connect_le(const uint8_t *addr, int addr_type)
{
    if (hci_stack->le_connecting_state == LE_CONNECTING_IDLE && !park.on)
        return gap_connect(addr, (bd_addr_type_t) addr_type);
    return park_connect(addr, (bd_addr_type_t) addr_type, 0);
}

/* The dongle refused our LE Create Connection 0x0C: one of its own still runs
 * (hci.c has dropped the connection and gone idle). Cancelled, then ours. */
uint8_t nbt_gap_connect_le_after_refusal(const uint8_t *addr, int addr_type)
{
    return park_connect(addr, (bd_addr_type_t) addr_type, 1);
}

int nbt_gap_le_parked(void)
{
    return park_conn() != NULL && hci_stack->le_connecting_state != LE_CONNECTING_DIRECT;
}

/* gap_connect_cancel() for the player's stop: a parked connection is dropped
 * as one not sent yet (its LE Connection Complete 0x02 at once, BTstack's way) */
uint8_t nbt_gap_connect_cancel_le(void)
{
    hci_connection_t *conn = park_conn();
    if (conn && conn->state == SENT_CREATE_CONNECTION && hci_stack->le_connecting_state != LE_CONNECTING_DIRECT)
        conn->state = SEND_CREATE_CONNECTION;
    park.on = 0;
    return gap_connect_cancel();
}

/* An LE Create Connection Cancel's Command Complete with an error (nothing to
 * cancel: the connect ended meanwhile): hci.c stays in LE_CONNECTING_CANCEL,
 * waiting for an event that does not come. Idle again, and the parked one sent. */
void nbt_le_cancel_answered(uint8_t status)
{
    hci_connection_t *conn;
    if (!status || hci_stack->le_connecting_state != LE_CONNECTING_CANCEL)
        return;
    hci_stack->le_connecting_state = LE_CONNECTING_IDLE;
    conn = park_conn();
    if (conn && hci_stack->le_connecting_request == LE_CONNECTING_DIRECT)
        conn->state = SEND_CREATE_CONNECTION;
    hci_run();
}

/* From the profiles' tick and after the LE events. 1: a parked connection was let go this time, 2: a cancel's
 * event that never came was given up on (no connection of ours parked). */
int nbt_le_park_tick(void)
{
    static uint32_t cancel_seen_at;
    static uint8_t cancel_seen;
    hci_connection_t *conn = park_conn();
    uint32_t now = park_now();
    /* (2026-12-05) any cancel whose LE Connection Complete never comes: hci.c's LE stays in LE_CONNECTING_CANCEL,
     * which holds every LE change after it (hci_run_general_gap_le returns false): the whitelist, scans, the next
     * connect. (A guard: on Dec 5, 3a201f3 at 455.757, the dongle took 1.8 s to answer such a cancel, and the
     * live log does not say whether its event came.) */
    if (hci_stack->le_connecting_state != LE_CONNECTING_CANCEL) {
        cancel_seen = 0;
    } else if (!cancel_seen) {
        cancel_seen = 1;
        cancel_seen_at = now;
    } else if (!conn && now - cancel_seen_at >= PARK_CANCEL_MS) {
        /* the event the controller owed, as it would have sent it (LE Connection Complete, Unknown Connection
         * Identifier, as central): hci.c ends the cancelled connect its own way (frees a stopped one and tells
         * the profiles, restarts one still asked for) */
        uint8_t ev[2 + 19];
        hci_connection_t *out = gap_get_outgoing_le_connection();
        memset(ev, 0, sizeof ev);
        ev[0] = HCI_EVENT_LE_META;
        ev[1] = 19;
        ev[2] = HCI_SUBEVENT_LE_CONNECTION_COMPLETE;
        ev[3] = ERROR_CODE_UNKNOWN_CONNECTION_IDENTIFIER;
        little_endian_store_16(ev, 4, HCI_CON_HANDLE_INVALID);
        ev[6] = HCI_ROLE_MASTER;
        if (out) {
            ev[7] = (uint8_t) out->address_type;
            reverse_bd_addr(out->address, &ev[8]);
        }
        cancel_seen = 0;
        event_handler(ev, sizeof ev);
        if (hci_stack->le_connecting_state == LE_CONNECTING_CANCEL)
            hci_stack->le_connecting_state = LE_CONNECTING_IDLE;
        hci_run();
        return 2;
    }
    if (!conn)
        return 0;
    if (hci_stack->le_connecting_state == LE_CONNECTING_DIRECT && conn->state == SENT_CREATE_CONNECTION &&
        !park.cancel) {
        park.on = 0;                        /* (sent by hci.c's restart: under way) */
        return 0;
    }
    if (park.cancel) {
        park_send_cancel();
        return 0;
    }
    if (hci_stack->le_connecting_state == LE_CONNECTING_CANCEL && now - park.cancel_at < PARK_CANCEL_MS)
        return 0;
    if (hci_stack->le_connecting_state == LE_CONNECTING_CANCEL) {
        hci_stack->le_connecting_state = LE_CONNECTING_IDLE;    /* (its event never came) */
    } else if (hci_stack->le_connecting_state == LE_CONNECTING_IDLE) {
        if (now - park.since < PARK_IDLE_MS)
            return 0;
    } else {
        /* (a whitelist connect still in the controller and hci.c's cancel of it not sent in PARK_CANCEL_MS: one
         * sent here) */
        if (now - park.since >= PARK_CANCEL_MS) {
            park.cancel = 1;
            park.since = now;
            park_send_cancel();
        }
        return 0;
    }
    if (conn->state == SENT_CREATE_CONNECTION) {
        hci_stack->le_connecting_request = LE_CONNECTING_DIRECT;
        conn->state = SEND_CREATE_CONNECTION;
    }
    park.on = 0;
    hci_run();
    return 1;
}
#endif
