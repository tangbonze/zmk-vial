#pragma once

#include <stdbool.h>
#include <stdint.h>

struct bt_conn;
int ft_vial_submit(struct bt_conn *conn, uint8_t sequence, const uint8_t *data);

#if IS_ENABLED(CONFIG_FT_VIAL_BLE)
#include <zephyr/bluetooth/conn.h>
bool ft_vial_ble_can_process(struct bt_conn *conn);
bool ft_vial_ble_reply(struct bt_conn *conn, uint8_t sequence, const uint8_t *data);
void ft_vial_ble_complete(struct bt_conn *conn);
bool ft_vial_ble_take_relock(void);
#endif
