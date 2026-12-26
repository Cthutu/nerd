=== case: local-opaque-handles ===
InstanceTag :: plex #c {}
DeviceTag :: plex #c {}
Instance :: ^InstanceTag
Device :: ^DeviceTag
DeviceAlias :: Device

impl Display for Device {
    show :: fn (_self: ^Self) => "device"
}

describe :: fn [T] (value: T) -> string
where T: Display {
    return value.show()
}

main :: fn () {
    instance: Instance = 0x1234.as(Instance)
    device: Device = 0x5678.as(Device)
    alias: DeviceAlias = device
    absent: Instance = nil
    prn($"{instance} {device} {alias} {absent}")
    prn($"{describe(instance)} {describe(device)}")
    prn($"{instance.show()} {device.show()}")
}
¬
0
¬
0x1234 device device nil
0x1234 device
0x1234 device
¬

¬

=== case: imported-opaque-handles ===
handles :: use opaque_handles
exports :: use opaque_handle_exports
other :: use other_opaque_handles

main :: fn () {
    instance: handles.Instance = 0x1234.as(handles.Instance)
    device: handles.Device = 0x5678.as(handles.Device)
    reexported: exports.Instance = handles.identity(instance)
    alias: exports.Device = device
    separate: other.Instance = nil
    assert exports.identity(reexported) == instance
    prn($"{instance} {device} {reexported} {alias}")
    prn($"{handles.describe(instance)} {handles.describe(device)}")
    prn($"{instance.show()} {device.show()}")
    prn($"{separate}")
}
¬
0
¬
0x1234 device 0x1234 device
0x1234 device
0x1234 device
other instance
¬

¬

=== case: separate-opaque-display-implementations ===
InstanceTag :: plex #c {}
DeviceTag :: plex #c {}
Instance :: ^InstanceTag
Device :: ^DeviceTag

impl Display for Instance {
    show :: fn (_self: ^Self) => "instance"
}

impl Display for Device {
    show :: fn (_self: ^Self) => "device"
}

main :: fn () {
    instance: Instance = nil
    device: Device = nil
    prn($"{instance} {device}")
}
¬
0
¬
instance device
¬

¬
