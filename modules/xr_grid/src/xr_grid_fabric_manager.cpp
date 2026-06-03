/**************************************************************************/
/*  xr_grid_fabric_manager.cpp                                             */
/**************************************************************************/

#include "xr_grid_fabric_manager.h"

#include "core/object/class_db.h"

void XrGridFabricManager::set_peer(const Ref<MultiplayerPeer> &p_peer) {
	peer = p_peer;
	if (peer.is_valid()) {
		state = STATE_CONNECTING;
	} else {
		state = STATE_DISCONNECTED;
	}
	emit_signal("connection_state_changed", state);
}

Error XrGridFabricManager::connect_to_zone(const String &p_address, int p_port) {
	(void)p_address;
	(void)p_port;
	ERR_FAIL_V_MSG(ERR_UNAVAILABLE,
			"XrGridFabricManager::connect_to_zone — the engine fork "
			"has no WebTransportPeer. Build the WebTransport addon or "
			"call set_peer with another MultiplayerPeer subclass.");
}

void XrGridFabricManager::send_entity(const PackedByteArray &p_packet) {
	if (peer.is_null() || state != STATE_CONNECTED) {
		return;
	}
	peer->set_target_peer(0);
	peer->set_transfer_mode(MultiplayerPeer::TRANSFER_MODE_UNRELIABLE);
	peer->put_packet(p_packet.ptr(), p_packet.size());
}

void XrGridFabricManager::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_PROCESS: {
			if (peer.is_null()) {
				return;
			}
			peer->poll();
			if (state == STATE_CONNECTING) {
				if (peer->get_connection_status() ==
						MultiplayerPeer::CONNECTION_CONNECTED) {
					local_player_id = peer->get_unique_id();
					state = STATE_CONNECTED;
					emit_signal("connection_state_changed", state);
				}
			}
			if (state != STATE_CONNECTED) {
				return;
			}
			++frame_counter;
			hlc_counter = 0;
			while (peer->get_available_packet_count() > 0) {
				const uint8_t *data = nullptr;
				int len = 0;
				if (peer->get_packet(&data, len) != OK || len <= 0) {
					break;
				}
				if (len == 100) {
					PackedByteArray pkt;
					pkt.resize(len);
					memcpy(pkt.ptrw(), data, len);
					emit_signal("entity_received", pkt);
				}
			}
		} break;
		case NOTIFICATION_READY:
			set_process(true);
			break;
		default:
			break;
	}
}

void XrGridFabricManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_peer", "peer"), &XrGridFabricManager::set_peer);
	ClassDB::bind_method(D_METHOD("get_peer"), &XrGridFabricManager::get_peer);
	ClassDB::bind_method(D_METHOD("connect_to_zone", "address", "port"),
			&XrGridFabricManager::connect_to_zone);
	ClassDB::bind_method(D_METHOD("send_entity", "packet"), &XrGridFabricManager::send_entity);
	ClassDB::bind_method(D_METHOD("get_state"), &XrGridFabricManager::get_state);
	ClassDB::bind_method(D_METHOD("get_local_player_id"), &XrGridFabricManager::get_local_player_id);
	ClassDB::bind_method(D_METHOD("get_frame_counter"), &XrGridFabricManager::get_frame_counter);
	ClassDB::bind_method(D_METHOD("get_hlc_counter"), &XrGridFabricManager::get_hlc_counter);
	ClassDB::bind_method(D_METHOD("increment_hlc_counter"),
			&XrGridFabricManager::increment_hlc_counter);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "peer",
						 PROPERTY_HINT_RESOURCE_TYPE, "MultiplayerPeer"),
			"set_peer", "get_peer");

	ADD_SIGNAL(MethodInfo("entity_received",
			PropertyInfo(Variant::PACKED_BYTE_ARRAY, "packet")));
	ADD_SIGNAL(MethodInfo("connection_state_changed",
			PropertyInfo(Variant::INT, "state")));

	BIND_ENUM_CONSTANT(STATE_DISCONNECTED);
	BIND_ENUM_CONSTANT(STATE_CONNECTING);
	BIND_ENUM_CONSTANT(STATE_CONNECTED);
}
