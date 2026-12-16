#include <zephyr/bluetooth/att.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>

#include "ft_vial_transport.h"

#define VIAL_SERVICE_UUID BT_UUID_128_ENCODE(0xfe11a100, 0x43dc, 0x4c75, 0x9946, 0x82a12695d783)
#define VIAL_REQUEST_UUID BT_UUID_128_ENCODE(0xfe11a101, 0x43dc, 0x4c75, 0x9946, 0x82a12695d783)
#define VIAL_RESPONSE_UUID BT_UUID_128_ENCODE(0xfe11a102, 0x43dc, 0x4c75, 0x9946, 0x82a12695d783)
#define CHUNK_SIZE 16
#define FRAME_SIZE (2 + CHUNK_SIZE)

K_MUTEX_DEFINE(session_lock);
static struct bt_conn *owner;
static uint8_t packet[2 * CHUNK_SIZE];
static uint8_t sequence;
static bool partial;
static bool pending;
static atomic_t relock;

static ssize_t receive(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf,
                       uint16_t len, uint16_t offset, uint8_t flags);

BT_GATT_SERVICE_DEFINE(ft_vial_service,
    BT_GATT_PRIMARY_SERVICE(BT_UUID_DECLARE_128(VIAL_SERVICE_UUID)),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(VIAL_REQUEST_UUID), BT_GATT_CHRC_WRITE,
                           BT_GATT_PERM_WRITE_ENCRYPT, NULL, receive, NULL),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(VIAL_RESPONSE_UUID), BT_GATT_CHRC_NOTIFY,
                           BT_GATT_PERM_NONE, NULL, NULL, NULL),
    BT_GATT_CCC(NULL, BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT));

static bool subscribed(struct bt_conn *conn) {
    return bt_gatt_is_subscribed(conn, &ft_vial_service.attrs[4], BT_GATT_CCC_NOTIFY);
}

static void release_owner(void) {
    bt_conn_unref(owner);
    owner = NULL;
    pending = false;
    partial = false;
    atomic_set(&relock, 1);
}

static void disconnected(struct bt_conn *conn, uint8_t reason) {
    k_mutex_lock(&session_lock, K_FOREVER);
    if (owner == conn) {
        release_owner();
    }
    k_mutex_unlock(&session_lock);
}

BT_CONN_CB_DEFINE(ft_vial_connection) = {.disconnected = disconnected};

static ssize_t receive(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf,
                       uint16_t len, uint16_t offset, uint8_t flags) {
    const uint8_t *frame = buf;
    if (offset || len != FRAME_SIZE || frame[1] > 1) {
        return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
    }
    if (!subscribed(conn)) {
        return BT_GATT_ERR(BT_ATT_ERR_CCC_IMPROPER_CONF);
    }

    ssize_t result = len;
    k_mutex_lock(&session_lock, K_FOREVER);
    if (owner && !subscribed(owner)) {
        release_owner();
    }
    if ((owner && owner != conn) || pending) {
        result = BT_GATT_ERR(BT_ATT_ERR_INSUFFICIENT_RESOURCES);
    } else if (frame[1] == 0) {
        if (!owner) {
            owner = bt_conn_ref(conn);
            atomic_set(&relock, 1);
        }
        sequence = frame[0];
        memcpy(packet, frame + 2, CHUNK_SIZE);
        partial = true;
    } else if (!partial || sequence != frame[0]) {
        result = BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
    } else {
        partial = false;
        memcpy(packet + CHUNK_SIZE, frame + 2, CHUNK_SIZE);
        bt_conn_ref(conn);
        if (ft_vial_submit(conn, sequence, packet)) {
            bt_conn_unref(conn);
            result = BT_GATT_ERR(BT_ATT_ERR_INSUFFICIENT_RESOURCES);
        } else {
            pending = true;
        }
    }
    k_mutex_unlock(&session_lock);
    return result;
}

bool ft_vial_ble_can_process(struct bt_conn *conn) {
    k_mutex_lock(&session_lock, K_FOREVER);
    if (owner && !subscribed(owner)) {
        release_owner();
    }
    bool allowed = conn ? owner == conn : owner == NULL;
    k_mutex_unlock(&session_lock);
    return allowed;
}

bool ft_vial_ble_take_relock(void) {
    return atomic_cas(&relock, 1, 0);
}

bool ft_vial_ble_reply(struct bt_conn *conn, uint8_t seq, const uint8_t *data) {
    uint8_t frame[FRAME_SIZE] = {seq};
    for (uint8_t i = 0; i < 2; ++i) {
        frame[1] = i;
        memcpy(frame + 2, data + i * CHUNK_SIZE, CHUNK_SIZE);
        if (bt_gatt_notify(conn, &ft_vial_service.attrs[4], frame, sizeof(frame))) {
            return false;
        }
    }
    return true;
}

void ft_vial_ble_complete(struct bt_conn *conn) {
    k_mutex_lock(&session_lock, K_FOREVER);
    if (owner == conn) {
        pending = false;
    }
    k_mutex_unlock(&session_lock);
}
