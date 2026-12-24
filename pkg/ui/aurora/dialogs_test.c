// Run in a private dbus-run-session, never on a user's desktop bus.
#include "dialogs.c"
#include <sys/wait.h>
#include <unistd.h>
#undef NDEBUG
#include <assert.h>

static void serve(int ready) {
    DBusConnection *bus=session();
    assert(bus && dbus_bus_request_name(bus,PORTAL,0,NULL)==DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER);
    assert(dbus_bus_request_name(bus,SHARE,0,NULL)==DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER);
    assert(write(ready,"!",1)==1);
    close(ready);
    const char *path="/org/freedesktop/portal/desktop/request/test/picker";
    for (int step=0;step<4;) {
        assert(dbus_connection_read_write(bus,100));
        DBusMessage *call=dbus_connection_pop_message(bus);
        if (!call) continue;
        if (dbus_message_get_type(call)!=DBUS_MESSAGE_TYPE_METHOD_CALL) {
            dbus_message_unref(call);
            continue;
        }
        DBusMessage *reply=dbus_message_new_method_return(call);
        assert(reply);
        if (step==3) {
            assert(dbus_message_is_method_call(call,SHARE,"share"));
            assert(dbus_message_has_signature(call,"a{sv}"));
            DBusMessageIter args,map,entry,v;
            dbus_message_iter_init(call,&args);
            dbus_message_iter_recurse(&args,&map);
            dbus_message_iter_recurse(&map,&entry);
            const char *key,*id;
            dbus_message_iter_get_basic(&entry,&key);
            assert(!strcmp(key,"uuid") && dbus_message_iter_next(&entry));
            dbus_message_iter_recurse(&entry,&v);
            dbus_message_iter_get_basic(&v,&id);
            assert(strlen(id)==36 && id[14]=='4');
        } else {
            assert(dbus_message_is_method_call(call,"org.freedesktop.portal.FileChooser",
                                               step==2?"SaveFile":"OpenFile"));
            assert(dbus_message_has_signature(call,"ssa{sv}"));
            assert(dbus_message_append_args(reply,DBUS_TYPE_OBJECT_PATH,&path,DBUS_TYPE_INVALID));
        }
        assert(dbus_connection_send(bus,reply,NULL));
        if (step<3) {
            DBusMessage *signal=dbus_message_new_signal(path,REQUEST,"Response");
            assert(signal && dbus_message_set_destination(signal,dbus_message_get_sender(call)));
            uint32_t code=step==1;
            const char *uri=step==2?"https://example.com/":"file:///tmp/%D0%AF%20a.txt";
            DBusMessageIter args,map,e,v,array;
            dbus_message_iter_init_append(signal,&args);
            assert(dbus_message_iter_append_basic(&args,DBUS_TYPE_UINT32,&code));
            assert(dbus_message_iter_open_container(&args,DBUS_TYPE_ARRAY,"{sv}",&map));
            assert(start_value(&map,&e,&v,"uris","as"));
            assert(dbus_message_iter_open_container(&v,DBUS_TYPE_ARRAY,"s",&array));
            assert(dbus_message_iter_append_basic(&array,DBUS_TYPE_STRING,&uri));
            assert(dbus_message_iter_close_container(&v,&array) && finish_value(&map,&e,&v));
            assert(dbus_message_iter_close_container(&args,&map));
            assert(dbus_connection_send(bus,signal,NULL));
            dbus_message_unref(signal);
        }
        dbus_connection_flush(bus);
        dbus_message_unref(reply);
        dbus_message_unref(call);
        step++;
    }
    disconnect_bus(bus);
}

int main(void) {
    uint8_t out[128];
    assert(local_path("file:///a%00b",out,sizeof out)<0);
    assert(local_path("file:///a%",out,sizeof out)<0);
    assert(local_path("file:///a%2fb",out,sizeof out)<0);
    assert(local_path("file://remote/a",out,sizeof out)<0);
    assert(local_path("file:///%ff",out,sizeof out)<0);
    assert(local_path("file:///a",out,2)<0);
    int pipefd[2];
    assert(!pipe(pipefd));
    pid_t pid=fork();
    assert(pid>=0);
    if (!pid) { close(pipefd[0]); serve(pipefd[1]); return 0; }
    close(pipefd[1]);
    assert(read(pipefd[0],out,1)==1);
    close(pipefd[0]);
    for (unsigned mode=0;mode<3;mode++) {
        assert(blood_ui_aurora_dialog(mode,NULL,0)==-2);
        assert(blood_ui_aurora_dialog(mode,NULL,0)==-1);
        int n;
        do {
            dbus_connection_read_write(pending.bus,10);
            n=blood_ui_aurora_dialog(3,out,sizeof out);
        } while (n==-2);
        if (!mode) assert(n==(int)strlen("/tmp/Я a.txt") && !strcmp((char *)out,"/tmp/Я a.txt"));
        else assert(n==(mode==1?0:-1));
        assert(!pending.bus);
    }
    assert(!blood_ui_aurora_share((const uint8_t *)"../x",4,out,1));
    assert(blood_ui_aurora_share((const uint8_t *)"test.txt",8,(const uint8_t *)"hello",5));
    int status;
    assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status));
    return 0;
}
