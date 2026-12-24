// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Test-only Settings endpoint on the isolated bus created by PortalTest.sh.
const { Gio, GLib } = imports.gi;
const group = 'org.freedesktop.appearance';
const key = 'color-scheme';
const path = '/org/freedesktop/portal/desktop';
const iface = 'org.freedesktop.portal.Settings';
const xml = `<node>
    <interface name="${iface}">
        <method name="ReadAll">
            <arg type="as" direction="in"/>
            <arg type="a{sa{sv}}" direction="out"/>
        </method>
        <signal name="SettingChanged">
            <arg type="s"/><arg type="s"/><arg type="v"/>
        </signal>
        <method name="Change">
            <arg type="s" direction="in"/><arg type="u" direction="in"/>
        </method>
    </interface>
</node>`;

if (GLib.getenv('PIPEVIEW_TEST_BUS') !== GLib.getenv('DBUS_SESSION_BUS_ADDRESS') ||
    !GLib.getenv('PIPEVIEW_TEST_BUS'))
    throw new Error('Run on the private test bus');

let preference = new GLib.Variant('u', 1);
const service = Gio.DBusExportedObject.wrapJSObject(xml, {
    ReadAll(namespaces) {
        if (!namespaces.includes(group))
            throw new Error('Missing appearance namespace');
        return { [group]: { [key]: preference } };
    },
    Change(name, value) {
        const setting = new GLib.Variant('u', value);
        if (name === key)
            preference = setting;
        service.emit_signal('SettingChanged', new GLib.Variant('(ssv)', [group, name, setting]));
    }
});
service.export(Gio.DBus.session, path);
Gio.bus_own_name_on_connection(Gio.DBus.session, 'org.freedesktop.portal.Desktop',
    Gio.BusNameOwnerFlags.NONE, null, null);
new GLib.MainLoop(null, false).run();
