#include <dbus/dbus.h>
#include "../ui_host_abi.h"

#define NGF "com.nokia.NonGraphicFeedback1"

DBusConnection *feedback_open(void) {
    DBusConnection *bus=dbus_bus_get_private(DBUS_BUS_SYSTEM,NULL);
    if (!bus) return NULL;
    dbus_connection_set_exit_on_disconnect(bus,FALSE);
    if (dbus_bus_name_has_owner(bus,NGF ".Backend",NULL)) return bus;
    dbus_connection_close(bus);
    dbus_connection_unref(bus);
    return NULL;
}

void feedback_close(DBusConnection *bus) {
    if (!bus) return;
    dbus_connection_close(bus);
    dbus_connection_unref(bus);
}

// NGF requires a nonempty a(sv), even for events with a system profile.
bool feedback_play(DBusConnection *bus,uint64_t kind) {
    if (!bus || kind>UI_HAPTIC_GENERIC || !dbus_connection_get_is_connected(bus)) return false;
    const char *event=kind==UI_HAPTIC_ALIGNMENT ? "feedback_drag_cross_boundary" :
                      kind==UI_HAPTIC_LEVEL_CHANGE ? "feedback_press_weak" : "feedback_press";
    const char *key="haptic.type", *value="touch";
    DBusMessage *msg=dbus_message_new_method_call(NGF ".Backend","/com/nokia/NonGraphicFeedback1",NGF,"Play");
    if (!msg) return false;
    DBusMessageIter args,array,pair,variant;
    dbus_message_iter_init_append(msg,&args);
    bool ok=false;
    if (dbus_message_iter_append_basic(&args,DBUS_TYPE_STRING,&event) &&
        dbus_message_iter_open_container(&args,DBUS_TYPE_ARRAY,"(sv)",&array) &&
        dbus_message_iter_open_container(&array,DBUS_TYPE_STRUCT,NULL,&pair) &&
        dbus_message_iter_append_basic(&pair,DBUS_TYPE_STRING,&key) &&
        dbus_message_iter_open_container(&pair,DBUS_TYPE_VARIANT,"s",&variant) &&
        dbus_message_iter_append_basic(&variant,DBUS_TYPE_STRING,&value) &&
        dbus_message_iter_close_container(&pair,&variant) &&
        dbus_message_iter_close_container(&array,&pair) &&
        dbus_message_iter_close_container(&args,&array)) {
        DBusMessage *reply=dbus_connection_send_with_reply_and_block(bus,msg,80,NULL);
        if (reply) {
            dbus_uint32_t id=0;
            ok=dbus_message_get_args(reply,NULL,DBUS_TYPE_UINT32,&id,DBUS_TYPE_INVALID) && id;
            dbus_message_unref(reply);
        }
    }
    dbus_message_unref(msg);
    return ok;
}
