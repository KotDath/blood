#include <dbus/dbus.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>

#define PORTAL "org.freedesktop.portal.Desktop"
#define REQUEST "org.freedesktop.portal.Request"
#define SHARE "org.sailfishos.share"

static DBusConnection *session(void) {
    DBusConnection *bus=dbus_bus_get_private(DBUS_BUS_SESSION,NULL);
    if (bus) dbus_connection_set_exit_on_disconnect(bus,FALSE);
    return bus;
}

static void disconnect_bus(DBusConnection *bus) {
    if (!bus) return;
    dbus_connection_close(bus);
    dbus_connection_unref(bus);
}

static bool start_value(DBusMessageIter *map,DBusMessageIter *entry,DBusMessageIter *v,
                        const char *key,const char *sig) {
    return dbus_message_iter_open_container(map,DBUS_TYPE_DICT_ENTRY,NULL,entry) &&
           dbus_message_iter_append_basic(entry,DBUS_TYPE_STRING,&key) &&
           dbus_message_iter_open_container(entry,DBUS_TYPE_VARIANT,sig,v);
}

static bool finish_value(DBusMessageIter *map,DBusMessageIter *entry,DBusMessageIter *v) {
    return dbus_message_iter_close_container(entry,v) && dbus_message_iter_close_container(map,entry);
}

static bool string_value(DBusMessageIter *map,const char *key,const char *s) {
    DBusMessageIter e,v;
    return start_value(map,&e,&v,key,"s") && dbus_message_iter_append_basic(&v,DBUS_TYPE_STRING,&s)
        && finish_value(map,&e,&v);
}

// Share only the caller-supplied bytes. Never ask the external service to open
// a path on behalf of the sandboxed process.
static DBusMessage *share_request(const char *name,const uint8_t *bytes,int n) {
    uint8_t id[16];
    if (getrandom(id,sizeof id,0)!=sizeof id) return NULL;
    id[6]=(id[6]&15)|0x40;
    id[8]=(id[8]&63)|0x80;
    char uuid[37];
    const char hex[]="0123456789abcdef";
    unsigned at=0;
    for (unsigned i=0;i<16;i++) {
        if (i==4 || i==6 || i==8 || i==10) uuid[at++]='-';
        uuid[at++]=hex[id[i]>>4];
        uuid[at++]=hex[id[i]&15];
    }
    uuid[at]=0;
    DBusMessage *m=dbus_message_new_method_call(SHARE,"/",SHARE,"share");
    if (!m) return NULL;
    DBusMessageIter args,map,e,v,list,item,resource,de,dv,data;
    dbus_message_iter_init_append(m,&args);
    if (dbus_message_iter_open_container(&args,DBUS_TYPE_ARRAY,"{sv}",&map) &&
        string_value(&map,"uuid",uuid) &&
        string_value(&map,"mimeType","text/plain") && string_value(&map,"title",name) &&
        start_value(&map,&e,&v,"resources","av") &&
        dbus_message_iter_open_container(&v,DBUS_TYPE_ARRAY,"v",&list) &&
        dbus_message_iter_open_container(&list,DBUS_TYPE_VARIANT,"a{sv}",&item) &&
        dbus_message_iter_open_container(&item,DBUS_TYPE_ARRAY,"{sv}",&resource) &&
        string_value(&resource,"name",name) && start_value(&resource,&de,&dv,"data","ay") &&
        dbus_message_iter_open_container(&dv,DBUS_TYPE_ARRAY,"y",&data) &&
        dbus_message_iter_append_fixed_array(&data,DBUS_TYPE_BYTE,&bytes,n) &&
        dbus_message_iter_close_container(&dv,&data) && finish_value(&resource,&de,&dv) &&
        dbus_message_iter_close_container(&item,&resource) && dbus_message_iter_close_container(&list,&item) &&
        dbus_message_iter_close_container(&v,&list) && finish_value(&map,&e,&v) &&
        dbus_message_iter_close_container(&args,&map)) return m;
    dbus_message_unref(m);
    return NULL;
}

uint64_t blood_ui_aurora_share(const uint8_t *name,uint64_t len,const uint8_t *bytes,uint64_t n) {
    if (!name || !len || len>255 || !bytes || !n || n>1048576 ||
        memchr(name,0,len) || memchr(bytes,0,n)) return 0;
    char leaf[256];
    memcpy(leaf,name,len);
    leaf[len]=0;
    if (!dbus_validate_utf8(leaf,NULL) || leaf[0]=='.' || strpbrk(leaf,"/\\\r\n")) return 0;
    char *text=malloc(n+1);
    if (!text) return 0;
    memcpy(text,bytes,n);
    text[n]=0;
    bool valid=dbus_validate_utf8(text,NULL);
    free(text);
    if (!valid) return 0;
    DBusMessage *m=share_request(leaf,bytes,(int)n);
    if (!m) return 0;
    DBusConnection *bus=session();
    DBusMessage *reply=bus?dbus_connection_send_with_reply_and_block(bus,m,1500,NULL):NULL;
    bool ok=reply!=NULL;
    if (reply) dbus_message_unref(reply);
    dbus_message_unref(m);
    disconnect_bus(bus);
    return ok;
}

static int digit(char c) {
    if (c>='0' && c<='9') return c-'0';
    if (c>='a' && c<='f') return c-'a'+10;
    if (c>='A' && c<='F') return c-'A'+10;
    return -1;
}

static int local_path(const char *uri,uint8_t *out,size_t cap) {
    if (strncmp(uri,"file:///",8) || uri[8]=='/' || !out) return -1;
    size_t n=0;
    for (const char *p=uri+7;*p;p++) {
        unsigned char c=*p;
        if (n+1>=cap || c=='?' || c=='#') return -1;
        if (c=='%') {
            int hi=digit(p[1]);
            if (hi<0 || digit(p[2])<0) return -1;
            c=hi*16+digit(p[2]);
            if (c=='/') return -1;
            p+=2;
        }
        if (c<32 || c==127) return -1;
        out[n++]=c;
    }
    out[n]=0;
    return dbus_validate_utf8((char *)out,NULL)?(int)n:-1;
}

// FileChooser Response is unicast. Keep the private connection until the
// response arrives; match both the unique sender and returned request path.
static _Thread_local struct {
    DBusConnection *bus;
    char *sender,*path;
} pending;

void aurora_dialog_close(void) {
    if (!pending.bus) return;
    DBusMessage *m=dbus_message_new_method_call(pending.sender,pending.path,REQUEST,"Close");
    if (m) {
        dbus_message_set_no_reply(m,TRUE);
        dbus_connection_send(pending.bus,m,NULL);
        dbus_connection_flush(pending.bus);
        dbus_message_unref(m);
    }
    disconnect_bus(pending.bus);
    pending.bus=NULL;
    free(pending.sender);
    free(pending.path);
}

static bool open_dialog(unsigned mode) {
    DBusConnection *bus=session();
    if (!bus) return false;
    DBusMessage *m=dbus_message_new_method_call(PORTAL,"/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.FileChooser",mode==2?"SaveFile":"OpenFile");
    const char *parent="",*title=mode==2?"Save file":mode?"Choose folder":"Open file";
    DBusMessageIter args,map,e,v;
    dbus_bool_t yes=TRUE;
    DBusMessage *reply=NULL;
    if (m && dbus_message_append_args(m,DBUS_TYPE_STRING,&parent,DBUS_TYPE_STRING,&title,DBUS_TYPE_INVALID)) {
        dbus_message_iter_init_append(m,&args);
        if (dbus_message_iter_open_container(&args,DBUS_TYPE_ARRAY,"{sv}",&map) &&
            (mode!=1 || (start_value(&map,&e,&v,"directory","b") &&
             dbus_message_iter_append_basic(&v,DBUS_TYPE_BOOLEAN,&yes) && finish_value(&map,&e,&v))) &&
            dbus_message_iter_close_container(&args,&map))
            reply=dbus_connection_send_with_reply_and_block(bus,m,1500,NULL);
    }
    if (m) dbus_message_unref(m);
    const char *path=NULL;
    if (reply && dbus_message_get_args(reply,NULL,DBUS_TYPE_OBJECT_PATH,&path,DBUS_TYPE_INVALID) &&
        dbus_message_get_sender(reply)) {
        pending.path=strdup(path);
        pending.sender=strdup(dbus_message_get_sender(reply));
        if (pending.path && pending.sender) pending.bus=bus;
        else { free(pending.path); free(pending.sender); }
    }
    if (reply) dbus_message_unref(reply);
    if (!pending.bus) disconnect_bus(bus);
    return pending.bus!=NULL;
}

static int response(DBusMessage *m,uint8_t *out,size_t cap) {
    if (!dbus_message_has_signature(m,"ua{sv}")) return -1;
    DBusMessageIter args,map,entry,v,uris;
    dbus_message_iter_init(m,&args);
    uint32_t code;
    dbus_message_iter_get_basic(&args,&code);
    if (code) return code==1?0:-1;
    dbus_message_iter_next(&args);
    dbus_message_iter_recurse(&args,&map);
    while (dbus_message_iter_get_arg_type(&map)==DBUS_TYPE_DICT_ENTRY) {
        const char *key;
        dbus_message_iter_recurse(&map,&entry);
        dbus_message_iter_get_basic(&entry,&key);
        if (!strcmp(key,"uris")) {
            dbus_message_iter_next(&entry);
            dbus_message_iter_recurse(&entry,&v);
            if (dbus_message_iter_get_arg_type(&v)!=DBUS_TYPE_ARRAY) return -1;
            dbus_message_iter_recurse(&v,&uris);
            if (dbus_message_iter_get_arg_type(&uris)!=DBUS_TYPE_STRING) return -1;
            const char *uri;
            dbus_message_iter_get_basic(&uris,&uri);
            return dbus_message_iter_next(&uris)?-1:local_path(uri,out,cap);
        }
        dbus_message_iter_next(&map);
    }
    return -1;
}

// 0/1/2 open file/directory/save, 3 poll, 4 cancel. -2 means pending.
int32_t blood_ui_aurora_dialog(uint64_t op,uint8_t *out,uint64_t cap) {
    if (op==4) { aurora_dialog_close(); return 0; }
    if (op<3) return !pending.bus && open_dialog(op)?-2:-1;
    if (op!=3 || !pending.bus) return -1;
    bool live=dbus_connection_read_write(pending.bus,0);
    DBusMessage *m;
    while ((m=dbus_connection_pop_message(pending.bus))) {
        if (dbus_message_is_signal(m,REQUEST,"Response") && dbus_message_has_sender(m,pending.sender)
            && dbus_message_has_path(m,pending.path)) {
            int result=response(m,out,cap);
            dbus_message_unref(m);
            disconnect_bus(pending.bus);
            pending.bus=NULL;
            free(pending.path);
            free(pending.sender);
            return result;
        }
        dbus_message_unref(m);
    }
    if (!live) { aurora_dialog_close(); return -1; }
    return -2;
}
