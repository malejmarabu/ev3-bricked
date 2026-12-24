// Bluetooth through the D-Bus interface of BlueZ.
//
//   PC -> brick   the brick is a network access point (NAP) in the bridge br0
//                 and has a serial port (SPP)
//   brick -> PC   "connect" joins the network of the other device if it offers
//                 one, otherwise its serial port
//
// ev3link, which uploads and runs programs, has its own service. A paired computer connects
// to it directly and needs no network.
//
// The serial port is the terminal /run/ev3/serial, so any language can use it
// like a file.
#include "services.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <dbus/dbus.h>
#include <fcntl.h>
#include <filesystem>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <termios.h>
#include <unistd.h>

namespace netd {

static const std::string kAdapter = "/org/bluez/hci0";
static constexpr const char* kBluez = "org.bluez";
static constexpr const char* kAgentPath = "/ev3/agent";
static constexpr const char* kSerialPath = "/ev3/serial";
static constexpr const char* kLinkPath = "/ev3/link";
static constexpr const char* kLinkSocket = "/run/ev3/link.sock";
static constexpr const char* kSerialLink = "/run/ev3/serial";
static constexpr const char* kNapUuid = "00001116-0000-1000-8000-00805f9b34fb";
static constexpr const char* kSerialUuid = "00001101-0000-1000-8000-00805f9b34fb";
static constexpr const char* kLinkUuid = "e5c33017-6b1f-4c0e-9d5a-001653ee3017";
static constexpr const char* kProperties = "org.freedesktop.DBus.Properties";

// ---------------------------------------------------------------- D-Bus helpers

static DBusMessage* method(const std::string& path, const char* interface, const char* name) {
    return dbus_message_new_method_call(kBluez, path.c_str(), interface, name);
}

static void append_variant(DBusMessageIter* to, int type, const void* value) {
    DBusMessageIter v;
    const char signature[2] = {static_cast<char>(type), 0};
    dbus_message_iter_open_container(to, DBUS_TYPE_VARIANT, signature, &v);
    dbus_message_iter_append_basic(&v, type, value);
    dbus_message_iter_close_container(to, &v);
}

static void append_option(DBusMessageIter* dict, const char* key, int type, const void* value) {
    DBusMessageIter e;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
    append_variant(&e, type, value);
    dbus_message_iter_close_container(dict, &e);
}

static std::string get_string(DBusMessageIter* it) {
    const int type = dbus_message_iter_get_arg_type(it);
    if (type != DBUS_TYPE_STRING && type != DBUS_TYPE_OBJECT_PATH) return {};
    const char* text = "";
    dbus_message_iter_get_basic(it, &text);
    return text;
}

static bool get_bool(DBusMessageIter* it) {
    dbus_bool_t b = FALSE;
    if (dbus_message_iter_get_arg_type(it) == DBUS_TYPE_BOOLEAN) dbus_message_iter_get_basic(it, &b);
    return b;
}

// Calls handler(key, iterator of the value) for a{s...}; unpacks variants.
template <typename Handler>
static void each_entry(DBusMessageIter* array, Handler handler) {
    if (dbus_message_iter_get_arg_type(array) != DBUS_TYPE_ARRAY) return;
    DBusMessageIter entries;
    for (dbus_message_iter_recurse(array, &entries);
         dbus_message_iter_get_arg_type(&entries) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&entries)) {
        DBusMessageIter e, value;
        dbus_message_iter_recurse(&entries, &e);
        const std::string key = get_string(&e);
        dbus_message_iter_next(&e);
        if (dbus_message_iter_get_arg_type(&e) == DBUS_TYPE_VARIANT) {
            dbus_message_iter_recurse(&e, &value);
            handler(key, &value);
        } else {
            handler(key, &e);
        }
    }
}

static std::string friendly(const std::string& name, const std::string& text) {
    auto is = [&](const char* s) { return name.find(s) != std::string::npos; };
    if (is("AuthenticationFailed") || is("AuthenticationRejected")) return "the other device ended the pairing";
    if (is("AuthenticationTimeout") || is("AuthenticationCanceled")) return "pairing was not confirmed in time";
    if (is("ConnectionAttemptFailed") || text.find("Host is down") != std::string::npos ||
        text.find("page-timeout") != std::string::npos) return "the device is not in range";
    if (is("NotReady")) return "Bluetooth is off";
    if (is("DoesNotExist") || is("UnknownObject")) return "unknown device, search again";
    auto says = [&](const char* s) { return text.find(s) != std::string::npos; };
    if (is("InProgress") || is("Busy") || says("busy") || says("in progress")) return "Bluetooth is busy, try it again";
    if (is("AlreadyConnected") || says("already-connected")) return "it is connected already";
    if (says("profile-unavailable") || says("sdp-search") || is("NotSupported") || says("not-supported"))
        return "the other device does not offer this service";
    if (says("refused") || says("aborted-by-remote") || says("reset by peer")) return "the other device refused the connection";
    if (says("key-missing") || says("Permission denied") || says("Invalid exchange"))
        return "the pairing is not valid any more. Forget it on both devices and pair again";
    if (says("imeout") || says("timed out")) return "the other device does not answer";
    if (says("canceled") || says("aborted-by-local")) return "the connection was cancelled";
    // the exact reason is in the log, on the screen nobody would understand it
    log("bluetooth: %s: %s", name.c_str(), text.c_str());
    return "the connection failed";
}

// ---------------------------------------------------------------- daemons

static bool adapter_present() { return exists("/sys/class/bluetooth/hci0"); }

void Bluetooth::start() {
    if (config_.bt && adapter_present()) start_daemons();
    else loop_.timer("bt-adapter", Ms(1000), [this] { start(); }); // the firmware is still loading
}

void Bluetooth::set_enabled(bool on) {
    config_.bt = on;
    config_.save();
    if (on) start();
    else stop_daemons();
}

void Bluetooth::start_daemons() {
    if (dbus_ > 0) return;
    for (const char* dir : {"/run/dbus", "/var/lib/dbus", "/var/lib/bluetooth"}) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
    }
    unlink("/run/dbus/pid");
    if (!exists("/etc/machine-id")) run({"dbus-uuidgen", "--ensure=/etc/machine-id"});
    dbus_ = loop_.spawn({"dbus-daemon", "--config-file=/etc/dbus-1/system.conf", "--nofork", "--nopidfile"},
                        [this](int status) {
        log("dbus-daemon exited (%d)", status);
        dbus_ = -1;
        stop_daemons();
        if (config_.bt) loop_.timer("bt-adapter", Ms(5000), [this] { start(); });
    });
    loop_.timer("bt-open", Ms(200), [this] { open_bus(); });
}

void Bluetooth::stop_daemons() {
    for (const char* t : {"bt-open", "bt-adapter", "bt-bluez"}) loop_.cancel(t);
    finish_request(false);
    close_serial();
    dhcp_.reset();
    client_interface_.clear();
    close_bus();
    loop_.stop(bluez_);
    loop_.stop(dbus_);
    // bluetoothd leaves the radio on
    if (!config_.bt && adapter_present())
        loop_.spawn({"btmgmt", "--index", "0", "power", "off"});
}

void Bluetooth::open_bus() {
    DBusError error = DBUS_ERROR_INIT;
    bus_ = dbus_connection_open_private("unix:path=/run/dbus/system_bus_socket", &error);
    if (bus_ && !dbus_bus_register(bus_, &error)) close_bus();
    if (!bus_) {
        dbus_error_free(&error);
        loop_.timer("bt-open", Ms(300), [this] { open_bus(); });
        return;
    }
    dbus_connection_set_exit_on_disconnect(bus_, FALSE);
    dbus_connection_add_filter(bus_, [](DBusConnection*, DBusMessage* m, void* self) {
        auto* bt = static_cast<Bluetooth*>(self);
        if (dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_SIGNAL) bt->on_signal(m);
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }, this, nullptr);
    static const DBusObjectPathVTable objects = {
        nullptr,
        [](DBusConnection* c, DBusMessage* m, void* self) {
            if (DBusMessage* r = static_cast<Bluetooth*>(self)->on_call(m)) {
                dbus_connection_send(c, r, nullptr);
                dbus_message_unref(r);
            }
            return DBUS_HANDLER_RESULT_HANDLED;
        }, nullptr, nullptr, nullptr, nullptr};
    dbus_connection_register_object_path(bus_, kAgentPath, &objects, this);
    dbus_connection_register_object_path(bus_, kSerialPath, &objects, this);
    dbus_connection_register_object_path(bus_, kLinkPath, &objects, this);
    dbus_bus_add_match(bus_, "type='signal',sender='org.bluez'", nullptr);
    dbus_bus_add_match(bus_, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.bluez'",
                       nullptr);
    dbus_connection_get_unix_fd(bus_, &bus_fd_);
    loop_.watch(bus_fd_, POLLIN, [this](short) { pump(); });
    pump();

    bluez_ = loop_.spawn({"/usr/libexec/bluetooth/bluetoothd", "-n"}, [this](int status) {
        log("bluetoothd exited (%d)", status);
        bluez_ = -1;
        ready_ = false;
        devices_.clear();
        loop_.timer("bt-bluez", Ms(3000), [this] { stop_daemons(); start(); });
    });
}

void Bluetooth::close_bus() {
    ready_ = scanning_ = false;
    loop_.cancel("bt-scan");
    if (const auto reply = std::exchange(scan_reply_, std::nullopt)) reply->error("Bluetooth is off");
    devices_.clear();
    if (!bus_) return;
    if (bus_fd_ >= 0) loop_.unwatch(bus_fd_);
    bus_fd_ = -1;
    dbus_connection_close(bus_);
    dbus_connection_unref(bus_);
    bus_ = nullptr;
}

void Bluetooth::pump() {
    if (!bus_) return;
    if (!dbus_connection_read_write(bus_, 0)) {
        // the bus is gone; its exit handler starts everything again
        if (bus_fd_ >= 0) loop_.unwatch(bus_fd_);
        return;
    }
    while (bus_ && dbus_connection_dispatch(bus_) == DBUS_DISPATCH_DATA_REMAINS) {}
    if (bus_) dbus_connection_flush(bus_);
}

void Bluetooth::call(DBusMessage* message, Done done) {
    if (!bus_) {
        dbus_message_unref(message);
        if (done) done(nullptr, "Bluetooth is off");
        return;
    }
    DBusPendingCall* pending = nullptr;
    dbus_connection_send_with_reply(bus_, message, &pending, DBUS_TIMEOUT_INFINITE);
    dbus_message_unref(message);
    if (pending) {
        dbus_pending_call_set_notify(pending, [](DBusPendingCall* p, void* data) {
            DBusMessage* r = dbus_pending_call_steal_reply(p);
            const auto& handler = *static_cast<Done*>(data);
            std::string error;
            if (dbus_message_get_type(r) == DBUS_MESSAGE_TYPE_ERROR) {
                const char* text = "";
                dbus_message_get_args(r, nullptr, DBUS_TYPE_STRING, &text, DBUS_TYPE_INVALID);
                error = friendly(dbus_message_get_error_name(r), text);
            }
            if (handler) handler(r, error);
            else if (!error.empty()) log("bluetooth: %s", error.c_str());
            dbus_message_unref(r);
        }, new Done(std::move(done)), [](void* data) { delete static_cast<Done*>(data); });
        dbus_pending_call_unref(pending);
    }
    dbus_connection_flush(bus_);
    // Signals read while a reply was awaited would otherwise wait for the next event.
    loop_.timer("bt-pump", Ms(0), [this] { pump(); });
}

void Bluetooth::set_property(const std::string& path, const char* interface, const char* name, int type,
                             const void* value) {
    DBusMessage* m = method(path, kProperties, "Set");
    DBusMessageIter it;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &interface);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &name);
    append_variant(&it, type, value);
    call(m, [name = std::string(name)](DBusMessage*, const std::string& error) {
        if (!error.empty()) log("bluetooth: %s: %s", name.c_str(), error.c_str());
    });
}

// ---------------------------------------------------------------- setup

// Runs when BlueZ has found the adapter.
void Bluetooth::setup() {
    if (ready_) return;
    ready_ = true;
    log("bluetooth: ready");
    trace_.start();

    const char* agent = kAgentPath;
    const char* capability = "DisplayYesNo";
    DBusMessage* m = method("/org/bluez", "org.bluez.AgentManager1", "RegisterAgent");
    dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &agent, DBUS_TYPE_STRING, &capability, DBUS_TYPE_INVALID);
    call(m, nullptr);
    m = method("/org/bluez", "org.bluez.AgentManager1", "RequestDefaultAgent");
    dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &agent, DBUS_TYPE_INVALID);
    call(m, nullptr);

    const char* nap = "nap";
    const char* bridge = Lan::kBridge;
    m = method(kAdapter, "org.bluez.NetworkServer1", "Register");
    dbus_message_append_args(m, DBUS_TYPE_STRING, &nap, DBUS_TYPE_STRING, &bridge, DBUS_TYPE_INVALID);
    call(m, nullptr);

    register_profile(kSerialPath, kSerialUuid, "EV3 serial port", 1); // the same channel as the LEGO firmware
    register_profile(kLinkPath, kLinkUuid, "EV3 programs", 22);

    apply_settings();
}

void Bluetooth::register_profile(const char* path, const char* uuid, const char* name, uint16_t number) {
    DBusMessage* m = method("/org/bluez", "org.bluez.ProfileManager1", "RegisterProfile");
    DBusMessageIter it, dict;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &path);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &uuid);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
    const dbus_uint16_t channel = number;
    const dbus_bool_t yes = TRUE, no = FALSE;
    append_option(&dict, "Name", DBUS_TYPE_STRING, &name);
    append_option(&dict, "Channel", DBUS_TYPE_UINT16, &channel);
    append_option(&dict, "RequireAuthentication", DBUS_TYPE_BOOLEAN, &yes);
    append_option(&dict, "RequireAuthorization", DBUS_TYPE_BOOLEAN, &yes);
    append_option(&dict, "AutoConnect", DBUS_TYPE_BOOLEAN, &no);
    dbus_message_iter_close_container(&it, &dict);
    call(m, nullptr);
}

void Bluetooth::apply_settings() {
    const char* adapter = "org.bluez.Adapter1";
    const char* name = dbus_validate_utf8(config_.bt_name.c_str(), nullptr) ? config_.bt_name.c_str() : "EV3";
    const dbus_bool_t yes = TRUE, visible = config_.bt_visible;
    const dbus_uint32_t forever = 0;
    set_property(kAdapter, adapter, "Alias", DBUS_TYPE_STRING, &name);
    set_property(kAdapter, adapter, "Powered", DBUS_TYPE_BOOLEAN, &yes);
    set_property(kAdapter, adapter, "DiscoverableTimeout", DBUS_TYPE_UINT32, &forever);
    set_property(kAdapter, adapter, "Discoverable", DBUS_TYPE_BOOLEAN, &visible);
    // BlueZ switches it on by itself at the start and refuses a request in that moment.
    loop_.timer("bt-pairable", Ms(1500), [this] {
        const dbus_bool_t pairable = config_.bt_visible;
        if (ready_) set_property(kAdapter, "org.bluez.Adapter1", "Pairable", DBUS_TYPE_BOOLEAN, &pairable);
    });
}

void Bluetooth::set_visible(bool on) {
    config_.bt_visible = on;
    config_.save();
    if (ready_) apply_settings();
}

// D-Bus ends a program that sends it a wrong text.
static bool valid_text(const std::string& text) {
    return std::none_of(text.begin(), text.end(), [](unsigned char c) { return c < ' '; }) &&
           dbus_validate_utf8(text.c_str(), nullptr);
}

bool Bluetooth::set_name(const std::string& name) {
    if (name.empty() || name.size() > 200 || !valid_text(name)) return false;
    config_.bt_name = name;
    config_.save();
    if (ready_) apply_settings();
    return true;
}

// ---------------------------------------------------------------- objects of BlueZ

void Bluetooth::update_device(const std::string& path, void* properties) {
    Device& d = devices_[path];
    const bool was_paired = d.paired, was_connected = d.connected;
    each_entry(static_cast<DBusMessageIter*>(properties), [&](const std::string& key, DBusMessageIter* v) {
        if (key == "Address") d.address = get_string(v);
        else if (key == "Alias") d.name = get_string(v);
        else if (key == "Name") d.named = true;
        else if (key == "Icon") d.icon = get_string(v);
        else if (key == "Paired") d.paired = get_bool(v);
        else if (key == "Trusted") d.trusted = get_bool(v);
        else if (key == "Connected") d.connected = get_bool(v);
        else if (key == "RSSI") {
            dbus_int16_t rssi = 0;
            dbus_message_iter_get_basic(v, &rssi);
            d.rssi = rssi;
        } else if (key == "UUIDs") {
            d.nap = d.serial = false;
            DBusMessageIter a;
            for (dbus_message_iter_recurse(v, &a); dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_STRING;
                 dbus_message_iter_next(&a)) {
                const std::string uuid = get_string(&a);
                if (uuid == kNapUuid) d.nap = true;
                if (uuid == kSerialUuid) d.serial = true;
            }
        }
    });
    if (d.paired != was_paired) log("bluetooth: %s %s", d.address.c_str(), d.paired ? "is paired" : "is not paired any more");
    if (d.connected != was_connected) {
        log("bluetooth: %s %s", d.address.c_str(), d.connected ? "connected" : "disconnected");
        if (d.connected) stop_scan();
    }
    if (d.paired && !was_paired && !d.trusted) {
        // paired with a confirmation, so it may use the services without asking
        const dbus_bool_t yes = TRUE;
        set_property(path, "org.bluez.Device1", "Trusted", DBUS_TYPE_BOOLEAN, &yes);
    }
}

void Bluetooth::load_objects(DBusMessage* reply) {
    DBusMessageIter it;
    if (!dbus_message_iter_init(reply, &it)) return;
    bool adapter = false;
    each_entry(&it, [&](const std::string& path, DBusMessageIter* interfaces) {
        each_entry(interfaces, [&](const std::string& interface, DBusMessageIter* properties) {
            if (interface == "org.bluez.Device1") update_device(path, properties);
            if (interface == "org.bluez.Adapter1" && path == kAdapter) {
                adapter = true;
                each_entry(properties, [&](const std::string& key, DBusMessageIter* v) {
                    if (key == "Address") address_ = get_string(v);
                });
            }
        });
    });
    if (adapter) setup();
}

void Bluetooth::on_signal(DBusMessage* m) {
    const char* path = dbus_message_get_path(m);
    DBusMessageIter it;
    if (!path || !dbus_message_iter_init(m, &it)) return;

    if (dbus_message_is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged")) {
        const char *name, *old_owner, *new_owner;
        if (dbus_message_get_args(m, nullptr, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old_owner,
                                  DBUS_TYPE_STRING, &new_owner, DBUS_TYPE_INVALID) && *new_owner)
            call(method("/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects"),
                 [this](DBusMessage* r, const std::string& error) { if (error.empty()) load_objects(r); });
    } else if (dbus_message_is_signal(m, kProperties, "PropertiesChanged")) {
        const std::string interface = get_string(&it);
        dbus_message_iter_next(&it);
        if (interface == "org.bluez.Device1" && devices_.contains(path)) update_device(path, &it);
        if (interface == "org.bluez.Network1" && devices_.contains(path)) {
            each_entry(&it, [&](const std::string& key, DBusMessageIter* v) {
                if (key == "Connected" && !get_bool(v) && dhcp_) {
                    log("bluetooth: network closed");
                    dhcp_.reset();
                    client_interface_.clear();
                }
            });
        }
    } else if (dbus_message_is_signal(m, "org.freedesktop.DBus.ObjectManager", "InterfacesAdded")) {
        const std::string object = get_string(&it);
        dbus_message_iter_next(&it);
        each_entry(&it, [&](const std::string& interface, DBusMessageIter* properties) {
            if (interface == "org.bluez.Device1") update_device(object, properties);
            if (interface == "org.bluez.Adapter1" && object == kAdapter) {
                each_entry(properties, [&](const std::string& key, DBusMessageIter* v) {
                    if (key == "Address") address_ = get_string(v);
                });
                setup();
            }
        });
    } else if (dbus_message_is_signal(m, "org.freedesktop.DBus.ObjectManager", "InterfacesRemoved")) {
        const std::string object = get_string(&it);
        dbus_message_iter_next(&it);
        DBusMessageIter a;
        for (dbus_message_iter_recurse(&it, &a); dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_STRING;
             dbus_message_iter_next(&a)) {
            const std::string interface = get_string(&a);
            if (interface == "org.bluez.Device1") devices_.erase(object);
            if (interface == "org.bluez.Adapter1" && object == kAdapter) ready_ = false;
        }
    }
}

// ---------------------------------------------------------------- calls from BlueZ

DBusMessage* Bluetooth::on_call(DBusMessage* m) {
    const std::string name = dbus_message_get_member(m) ? dbus_message_get_member(m) : "";
    DBusMessageIter it;
    const bool has_args = dbus_message_iter_init(m, &it);
    const std::string device = has_args ? get_string(&it) : "";
    auto refuse = [&] { return dbus_message_new_error(m, "org.bluez.Error.Rejected", "refused"); };

    if (dbus_message_has_path(m, kLinkPath)) {
        int fd = -1;
        if (name != "NewConnection") return dbus_message_new_method_return(m);
        if (dbus_message_iter_next(&it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_UNIX_FD)
            dbus_message_iter_get_basic(&it, &fd);
        const bool passed = fd >= 0 && pass_to_link(fd);
        if (fd >= 0) close(fd);
        return passed ? dbus_message_new_method_return(m) : refuse();
    }

    if (dbus_message_has_path(m, kSerialPath)) {
        if (name == "NewConnection") {
            int fd = -1;
            if (dbus_message_iter_next(&it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_UNIX_FD)
                dbus_message_iter_get_basic(&it, &fd);
            if (fd < 0) return refuse();
            serial_peer_ = device;
            open_serial(fd);
        } else if (name == "RequestDisconnection") {
            close_serial();
        }
        return dbus_message_new_method_return(m);
    }

    if (name == "RequestConfirmation" || name == "RequestAuthorization") {
        std::string code;
        if (name == "RequestConfirmation" && dbus_message_iter_next(&it)) {
            dbus_uint32_t number = 0;
            dbus_message_iter_get_basic(&it, &number);
            char text[8];
            std::snprintf(text, sizeof(text), "%06u", number);
            code = text;
        }
        // The user of the brick started this pairing, the other side confirms the code.
        if (!pairing_.empty() && device == pairing_) return dbus_message_new_method_return(m);
        finish_request(false);
        stop_scan();
        log("bluetooth: %s wants to pair", device.c_str());
        request_ = Request{device, code, dbus_message_ref(m)};
        loop_.timer("bt-request", Ms(30000), [this] {
            log("bluetooth: nobody confirmed the pairing");
            finish_request(false);
        });
        return nullptr; // answered later
    }
    if (name == "RequestPinCode") {
        // very old devices; the same PIN as the LEGO firmware
        log("bluetooth: %s asks for a PIN", device.c_str());
        DBusMessage* r = dbus_message_new_method_return(m);
        const char* pin = pin_.empty() ? "1234" : pin_.c_str();
        dbus_message_append_args(r, DBUS_TYPE_STRING, &pin, DBUS_TYPE_INVALID);
        return r;
    }
    if (name == "AuthorizeService") {
        const auto d = devices_.find(device);
        return d != devices_.end() && d->second.paired ? dbus_message_new_method_return(m) : refuse();
    }
    if (name == "Cancel") {
        if (request_) {
            log("bluetooth: the other side cancelled the pairing");
            dbus_message_unref(request_->message);
            request_.reset();
        }
        loop_.cancel("bt-request");
        return dbus_message_new_method_return(m);
    }
    if (name == "Release" || name == "DisplayPinCode" || name == "DisplayPasskey")
        return dbus_message_new_method_return(m);
    return refuse();
}

void Bluetooth::finish_request(bool accept) {
    loop_.cancel("bt-request");
    if (!request_) return;
    const Request r = *std::exchange(request_, std::nullopt);
    DBusMessage* answer = accept ? dbus_message_new_method_return(r.message)
                                 : dbus_message_new_error(r.message, "org.bluez.Error.Rejected", "refused");
    if (bus_) {
        dbus_connection_send(bus_, answer, nullptr);
        dbus_connection_flush(bus_);
    }
    dbus_message_unref(answer);
    dbus_message_unref(r.message);
}

void Bluetooth::answer(bool yes, const Reply& reply) {
    if (!request_) return reply.error("nobody wants to pair");
    finish_request(yes);
    reply.ok();
}

// ---------------------------------------------------------------- commands

std::string Bluetooth::find(const std::string& address) const {
    for (const auto& [path, d] : devices_)
        if (strcasecmp(d.address.c_str(), address.c_str()) == 0) return path;
    return {};
}

// address, name, paired, connected, signal, kind, offers a network
std::string Bluetooth::describe() const {
    std::vector<const Device*> order;
    for (const auto& [path, d] : devices_)
        if (d.paired || d.connected || d.named) order.push_back(&d);
    std::sort(order.begin(), order.end(), [](const Device* a, const Device* b) {
        if (a->connected != b->connected) return a->connected;
        if (a->paired != b->paired) return a->paired;
        return a->name < b->name;
    });
    std::string out;
    for (const Device* d : order)
        out += d->address + '\t' + escape(d->name) + '\t' + (d->paired ? '1' : '0') + '\t' +
               (d->connected ? '1' : '0') + '\t' + std::to_string(d->rssi) + '\t' + d->icon + '\t' +
               (d->nap ? '1' : '0') + '\n';
    return out;
}

void Bluetooth::list(const Reply& reply) { reply.ok(describe()); }

// While the brick searches, it hardly hears a computer that wants to connect. The
// search therefore ends as soon as anybody connects.
void Bluetooth::stop_scan() {
    loop_.cancel("bt-scan");
    if (!std::exchange(scanning_, false)) return;
    if (ready_) call(method(kAdapter, "org.bluez.Adapter1", "StopDiscovery"), [](DBusMessage*, const std::string&) {});
    if (const auto reply = std::exchange(scan_reply_, std::nullopt)) reply->ok(describe());
}

void Bluetooth::scan(const Reply& reply, int seconds, int patience) {
    if (!ready_) {
        if (!config_.bt) return reply.error("Bluetooth is off");
        if (!adapter_present() || patience == 0) return reply.error("no Bluetooth adapter");
        // just switched on
        loop_.timer("bt-wait", Ms(500), [=, this] { scan(reply, seconds, patience - 1); });
        return;
    }
    if (scanning_ || request_ || !pairing_.empty()) return reply.ok(describe());
    // only the classic radio, which has the network and the serial port
    DBusMessage* m = method(kAdapter, "org.bluez.Adapter1", "SetDiscoveryFilter");
    DBusMessageIter it, dict;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
    const char* transport = "bredr";
    append_option(&dict, "Transport", DBUS_TYPE_STRING, &transport);
    dbus_message_iter_close_container(&it, &dict);
    call(m, nullptr);
    scanning_ = true;
    scan_reply_ = reply;
    call(method(kAdapter, "org.bluez.Adapter1", "StartDiscovery"), [=, this](DBusMessage*, const std::string& error) {
        if (!error.empty()) {
            scanning_ = false;
            scan_reply_.reset();
            return reply.error(error);
        }
        if (scanning_) loop_.timer("bt-scan", Ms(seconds * 1000), [this] { stop_scan(); });
    });
}

void Bluetooth::pair(const std::string& address, const Reply& reply, const std::string& pin) {
    if (pin.size() > 16 || !valid_text(pin)) return reply.error("bad PIN");
    pin_ = pin;
    const std::string path = find(address);
    if (path.empty()) return reply.error("unknown device, search again");
    if (devices_[path].paired) return reply.ok();
    if (!pairing_.empty()) return reply.error("another pairing is in progress");
    stop_scan();
    pairing_ = path;
    // BlueZ has no limit for a computer that never confirms the code
    loop_.timer("bt-pair", Ms(45000), [=, this] {
        pairing_.clear();
        if (bus_) call(method(path, "org.bluez.Device1", "CancelPairing"), nullptr);
        reply.error("pairing was not confirmed in time");
    });
    call(method(path, "org.bluez.Device1", "Pair"), [=, this](DBusMessage*, const std::string& error) {
        if (pairing_ != path) return; // the time was up, this is only the end of the cancelled pairing
        loop_.cancel("bt-pair");
        pairing_.clear();
        error.empty() ? reply.ok() : reply.error(error);
    });
}

void Bluetooth::connect(const std::string& address, const std::string& service, const Reply& reply) {
    const std::string path = find(address);
    if (path.empty()) return reply.error("unknown device, search again");
    const Device& d = devices_[path];
    if (!d.paired)
        return pair(address, Reply([=, this](const std::string& result) {
            if (result.starts_with("ok")) connect(address, service, reply);
            else reply.error(unescape(trim(result.substr(result.find('\t') + 1))));
        }));
    if (service != "serial" && d.nap) {
        const char* role = "nap";
        DBusMessage* m = method(path, "org.bluez.Network1", "Connect");
        dbus_message_append_args(m, DBUS_TYPE_STRING, &role, DBUS_TYPE_INVALID);
        return call(m, [=, this](DBusMessage* r, const std::string& error) {
            const char* interface = "";
            if (!error.empty()) return reply.error(error);
            dbus_message_get_args(r, nullptr, DBUS_TYPE_STRING, &interface, DBUS_TYPE_INVALID);
            start_client(interface);
            reply.ok("network\n");
        });
    }
    if (service != "network" && d.serial) {
        const char* uuid = kSerialUuid;
        DBusMessage* m = method(path, "org.bluez.Device1", "ConnectProfile");
        dbus_message_append_args(m, DBUS_TYPE_STRING, &uuid, DBUS_TYPE_INVALID);
        return call(m, [=](DBusMessage*, const std::string& error) {
            error.empty() ? reply.ok("serial\n") : reply.error(error);
        });
    }
    reply.error("this device shares no network, connect from it to the brick");
}

void Bluetooth::start_client(const std::string& interface) {
    client_interface_ = interface;
    iface::up(interface);
    dhcp_ = std::make_unique<DhcpClient>(loop_, interface, 20);
    dhcp_->start();
}

void Bluetooth::disconnect(const std::string& address, const Reply& reply) {
    const std::string path = find(address);
    if (path.empty()) return reply.error("unknown device");
    call(method(path, "org.bluez.Device1", "Disconnect"), [=](DBusMessage*, const std::string& error) {
        error.empty() ? reply.ok() : reply.error(error);
    });
}

void Bluetooth::forget(const std::string& address, const Reply& reply) {
    const std::string path = find(address);
    if (path.empty()) return reply.error("unknown device");
    const char* device = path.c_str();
    DBusMessage* m = method(kAdapter, "org.bluez.Adapter1", "RemoveDevice");
    dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &device, DBUS_TYPE_INVALID);
    call(m, [=](DBusMessage*, const std::string& error) { error.empty() ? reply.ok() : reply.error(error); });
}

void Bluetooth::links_changed() {
    if (!client_interface_.empty() && !iface::present(client_interface_)) {
        dhcp_.reset();
        client_interface_.clear();
    }
}

void Bluetooth::status(Fields& out) const {
    std::string connected;
    for (const auto& [path, d] : devices_)
        if (d.connected) connected += (connected.empty() ? "" : ", ") + d.name;
    out.add("bt.on", config_.bt);
    out.add("bt.state", !adapter_present() ? "missing" : !config_.bt ? "off" : !ready_ ? "starting"
                        : !connected.empty() ? "connected" : "on");
    out.add("bt.visible", config_.bt_visible);
    out.add("bt.name", config_.bt_name);
    out.add("bt.address", address_);
    out.add("bt.device", connected);
    out.add("bt.scanning", scanning_);
    out.add("bt.ip", client_interface_.empty() ? "" : iface::ipv4(client_interface_));
    out.add("bt.serial", serial_ >= 0);
    if (request_) {
        const auto d = devices_.find(request_->device);
        out.add("bt.request", d != devices_.end() ? d->second.name : request_->device);
        out.add("bt.code", request_->code);
    }
}

// ---------------------------------------------------------------- programs from a computer

bool Bluetooth::pass_to_link(int fd) {
    const int to = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::strncpy(a.sun_path, kLinkSocket, sizeof(a.sun_path) - 1);
    char byte = 0;
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
    iovec io{&byte, 1};
    msghdr m{};
    m.msg_iov = &io;
    m.msg_iovlen = 1;
    m.msg_control = control;
    m.msg_controllen = sizeof(control);
    cmsghdr* c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    std::memcpy(CMSG_DATA(c), &fd, sizeof(fd));
    const bool ok = ::connect(to, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0 && sendmsg(to, &m, MSG_NOSIGNAL) == 1;
    if (!ok) log("bluetooth: ev3link does not run: %s", std::strerror(errno));
    close(to);
    return ok;
}

// ---------------------------------------------------------------- serial port

// Copies between the RFCOMM socket and a pseudo terminal that programs open.
void Bluetooth::open_serial(int fd) {
    close_serial();
    pty_ = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC | O_NONBLOCK);
    char name[64];
    if (pty_ < 0 || grantpt(pty_) || unlockpt(pty_) || ptsname_r(pty_, name, sizeof(name))) {
        close(fd);
        close_serial();
        return;
    }
    // Keeping it open here saves the data while no program is reading.
    pty_slave_ = open(name, O_RDWR | O_NOCTTY | O_CLOEXEC);
    termios t;
    tcgetattr(pty_slave_, &t);
    cfmakeraw(&t);
    tcsetattr(pty_slave_, TCSANOW, &t);
    unlink(kSerialLink);
    (void)!symlink(name, kSerialLink);
    serial_ = fd;
    fcntl(serial_, F_SETFL, fcntl(serial_, F_GETFL) | O_NONBLOCK);
    log("bluetooth: serial port open");

    auto copy = [this](int from, int to) {
        char buf[1024];
        const ssize_t n = read(from, buf, sizeof(buf));
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
            close_serial();
            return;
        }
        for (ssize_t done = 0; done < n;) {
            const ssize_t w = write(to, buf + done, static_cast<size_t>(n - done));
            if (w > 0) { done += w; continue; }
            if (errno != EAGAIN) break;
            pollfd p{to, POLLOUT, 0};
            if (poll(&p, 1, 50) <= 0) break; // nobody reads, drop the rest
        }
    };
    loop_.watch(serial_, POLLIN, [this, copy](short) { copy(serial_, pty_); });
    loop_.watch(pty_, POLLIN, [this, copy](short) { copy(pty_, serial_); });
}

void Bluetooth::close_serial() {
    if (serial_ >= 0) log("bluetooth: serial port closed");
    for (int* fd : {&serial_, &pty_}) if (*fd >= 0) loop_.unwatch(*fd);
    for (int* fd : {&serial_, &pty_, &pty_slave_}) {
        if (*fd >= 0) close(*fd);
        *fd = -1;
    }
    unlink(kSerialLink);
}

} // namespace netd
