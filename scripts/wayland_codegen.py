#!/usr/bin/python3
import sys
import os
from typing import Literal
import xml.etree.ElementTree as ET
from dataclasses import dataclass

WL_TYPES = {
    "int":      "chrm_wl_int",
    "uint":     "chrm_wl_uint",
    "fixed":    "chrm_wl_fixed",
    "object":   "chrm_wl_object_id",
    "new_id":   "chrm_wl_new_id",
    "string":   "chrm_wl_string",
    "array":    "chrm_wl_array",
    "fd":       "chrm_wl_fd",
    "enum":     "chrm_wl_enum",
}

SIGNATURE = {
    "int":      "i",
    "uint":     "u",
    "fixed":    "f",
    "object":   "o",
    "new_id":   "n",
    "string":   "s",
    "array":    "a",
    "fd":       "F",
    "enum":     "e",
}


@dataclass
class Event:
    repr: str
    name: str

    since: int
    deprecated_since: int

@dataclass
class Request:
    name: str

    is_destructor: bool
    func_decl: str
    register_field: str
    listener_field: str 

    since: int
    deprecated_since: int

@dataclass
class Enum:
    name: str
    repr: str
    since: int
    deprecated_since: int


def parse_event(interface_name: str, event: ET.Element, event_n: int, file_type: Literal["h", "c"]) -> Event:
    s = """"""

    since = int(event.get("since", 0))
    deprecated_since = int(event.get("deprecated-since", 0))
    event_name = event.get("name")

    desc = next((c for c in event if c.tag == "description"), None)
    if file_type == "h" and desc is not None and desc.text:
        s += f" /* {desc.text.strip()} */\n"

    args = [c for c in event if c.tag == "arg"]
    s+=f"CHRM_WL_EVENT {interface_name}_{event_name}(struct chrm_wl_connection *conn, chrm_wl_object_id {interface_name}{", " if args else ""}"

    signature = []
    arg_names = []

    for arg in args:
        attrs = arg.attrib
        arg_wl_type = attrs["type"]
        if not attrs.get("enum"):
            arg_c_type = WL_TYPES[arg_wl_type]
        elif "." in attrs['enum']:
            arg_c_type = f"enum {attrs['enum'].replace('.', '_')}_enum"
        else:
            arg_c_type = f"enum {interface_name}_{attrs['enum']}_enum"
        signature.append(SIGNATURE[arg_wl_type])

        arg_name = attrs["name"] if not attrs.get("interface") else attrs["interface"]
        arg_names.append(arg_name)

        if arg_c_type == "chrm_wl_array":
            s+=f"{arg_c_type} *{arg_name}"

        elif arg != args[-1]:
            s+=f"{arg_c_type} {arg_name}, "

        else:
            s+=f"{arg_c_type} {arg_name}"

    signature = f'"{"".join(signature)}"'

    if file_type == "h":
        s+=");\n\n"

    else:
        s+=") {\n"
        s+=f"  struct chrm_wl_message msg = {{{interface_name}, {event_n}, {signature if args else "{0}"}, \"{event_name}\"}};\n"
        s+=f"  return chrm_wl_connection_post(conn, &msg, {len(args)}{", " + ', '.join(arg_names) if args else ""});\n"
        s+="}\n"

    return Event(s, event_name, since, deprecated_since)

def parse_events(interface_name: str, events: list[ET.Element], file_type: Literal["h", "c"]) -> str:
    s = """"""

    for i, ev in enumerate(events):
        event = parse_event(interface_name, ev, i, file_type);
        if event.since and file_type == "h":
            s+=f"#define {interface_name.upper()}_{event.name.upper()}_SINCE {event.since}\n\n"
        if event.deprecated_since and file_type == "h":
            s+=f"#define {interface_name.upper()}_{event.name.upper()}_DEPRECATED_SINCE {event.deprecated_since}\n\n"
        s+=event.repr

    return s

def parse_request(interface_name: str, request: ET.Element, file_type: Literal["h", "c"]) -> Request:
    struct = """"""
    decl = """"""

    since = int(request.get("since", 0))
    deprecated_since = int(request.get("deprecated-since", 0))

    request_name = request.get("name")
    is_destructor = request.get("type", "") == "destructor"
    listener = f"int (*{request_name})(struct chrm_wl_connection *, chrm_wl_args, void *);"

    desc = next((c for c in request if c.tag == "description"), None)
    if interface_name == "wl_registry" and request_name == "bind":
        args = [
            ET.Element("arg", {"name": "name",      "type": "uint"}),
            ET.Element("arg", {"name": "interface", "type": "string"}),
            ET.Element("arg", {"name": "version",   "type": "uint"}),
            ET.Element("arg", {"name": "id",        "type": "new_id"}),
        ]
    else:
        args = [c for c in request if c.tag == "arg"]

    nargs = len(args)

    signature_list = [SIGNATURE[arg.attrib['type']] for arg in args]
    signature = f'"{"".join(signature_list)}"'

    struct +=  f'    {{{f"\"{request_name}\",":<25} {f"{interface_name}_{request_name},":<30} {f"{nargs},":<3} {signature if nargs > 0 else '{0}'}}},\n'

    if file_type == "h":
        if desc is not None and desc.text:
            if args:
                decl += f"   /* {desc.text.strip()}\n\n"

            else: 
                decl += f"   /* {desc.text.strip()} */\n"

        elif args:
            decl = "   /*\n"

        for i, arg in enumerate(args, 1):
            attrs = arg.attrib
            arg_name = attrs["name"]
            arg_iface = attrs.get("interface")
            arg_wl_type = attrs["type"]
            if not attrs.get("enum"):
                arg_c_type = WL_TYPES[arg_wl_type]
            elif "." in attrs['enum']:
                arg_c_type = f"enum {attrs['enum'].replace('.', '_')}_enum"
            else:
                arg_c_type = f"enum {interface_name}_{attrs['enum']}_enum"

            if arg_iface:
                decl+=f"    @[{i}] {arg_name}: {arg_c_type} [[{arg_iface}]]\n"
            else:
                decl+=f"    @[{i}] {arg_name}: {arg_c_type}\n"

        if args:
            decl += "   */\n"

    decl+=f"CHRM_WL_REQUEST {interface_name}_{request_name}(struct chrm_wl_connection *conn, chrm_wl_args args);\n"

    return Request(request_name, is_destructor, decl, struct, listener, since, deprecated_since)

def parse_requests(interface: ET.Element, requests: list[ET.Element], file_type: Literal["h", "c"]) -> str:
    s = """"""

    interface_name = interface.get('name', '')
    interface_version = interface.get('version', 1)

    if not requests and file_type == "c":
        return f"CHRM_WL_INTERFACE_REGISTER({interface_name}, {interface_version}, 0, -1, {{}})\n"
    if not requests:
        return ""

    reqs = [parse_request(interface_name, req, file_type) for req in requests]

    if file_type == "h":
        for request in reqs:
            if request.since:
                s+=f"#define {interface_name.upper()}_{request.name.upper()}_SINCE {request.since}\n\n"
            if request.deprecated_since:
                s+=f"#define {interface_name.upper()}_{request.name.upper()}_DEPRECATED_SINCE {request.deprecated_since}\n\n"
            s += request.func_decl + "\n"

        s+=f"struct {interface_name} {{\n"
        for request in reqs:
            s+="  " + request.listener_field + "\n"
        s+="};\n"
        s+=f"void {interface_name}_listen(struct {interface_name} *st, void *userdata);\n"

    if file_type == "c":
        destr = -1
        for i, request in enumerate(reqs):
            if request.is_destructor:
                destr = i

        s+=f"CHRM_WL_INTERFACE_REGISTER({interface_name}, {interface_version}, {len(reqs)}, {destr}, \n"
        for i, request in enumerate(reqs):
            s+=request.register_field

        s+=")\n"

        s+=f"void {interface_name}_listen(struct {interface_name} *st, void *userdata) {{\n"
        s+=f"  chrm_wl_interface_add_listener(\"{interface_name}\", st, userdata);\n"
        s+="}\n"

    return s

def parse_enum(interface_name: str, enum: ET.Element) -> Enum:
    s = """"""

    desc = next((c for c in enum if c.tag == "description"), None)
    if desc is not None and desc.text:
        s += f" /* {desc.text.strip()} */\n"

    name = enum.get('name')
    basename = f"{interface_name}_{name}"
    since = int(enum.get("since", 0))
    deprecated_since = int(enum.get("deprecated-since", 0))

    s += f"enum {basename}_enum {{\n"
    for child in enum:
        if child.tag == "entry":
            entry_name = child.get('name')
            assert(entry_name)

            c_since = int(child.get("since", 0))
            if c_since:
                s+=f"#define {interface_name.upper()}_{entry_name.upper()}_SINCE {c_since}\n"

            c_deprecated_since = int(child.get("deprecated-since", 0))
            if c_deprecated_since:
                s+=f"#define {interface_name.upper()}_{entry_name.upper()}_DEPRECATED_SINCE {c_deprecated_since}\n"

            s += f"  {basename.upper()}_{entry_name.upper()} = {child.get('value')},\n"

    s += "};\n"
    return Enum(name, s, since, deprecated_since)

def parse_enums(interface_name: str, enums: list[ET.Element]) -> str:
    s = """"""
    for e in enums:
        enum = parse_enum(interface_name, e)
        if enum.since:
            s+=f"#define {interface_name.upper()}_{enum.name.upper()}_SINCE {enum.since}\n"
        if enum.deprecated_since:
            s+=f"#define {interface_name.upper()}_{enum.name.upper()}_DEPRECATED_SINCE {enum.deprecated_since}\n"
        s+= enum.repr+'\n'
    return s


def parse_interface(interface: ET.Element, file_type: Literal["h", "c"]) -> tuple[list[str], str]:
    s = """"""
    attrs = interface.attrib
    interface_name = attrs['name']
    events =[]
    requests = []
    enums = []
    enums_s = []

    for child in interface:
        match child.tag:
            case "event": events.append(child)
            case "request": requests.append(child) 
            case "enum": enums.append(child)

    enums_s.append(parse_enums(interface_name, enums))
    s+=parse_events(interface_name, events, file_type)
    s+=parse_requests(interface, requests, file_type)

    s+="\n"
    return enums_s, s

def parse(xml_path: str, basename: str) -> None:
    tree = ET.parse(xml_path)
    root = tree.getroot()

    h_guard_name = f"CHARM_{os.path.basename(basename).replace("-", "_").upper()}_H"

    with open(f"{basename}.h", "w") as f:
        f.write(f'/* auto-generated */\n')
        f.write(f'#ifndef {h_guard_name}\n')
        f.write(f'#define {h_guard_name}\n\n')

        f.write('#include <stdint.h>\n')
        f.write('#include "wayland/types.h"\n')

        if os.path.basename(basename) != "wayland":
            f.write('#include "wayland/proto/wayland.h"\n')

        f.write('\n\n')

        enums_s = []
        interfaces_s = []

        for child in root:
            if child.tag == "interface":
                enums, interface = parse_interface(child, "h")
                enums_s.append(enums)
                interfaces_s.append(interface)

        for enum in [b for a in enums_s for b in a]:
            f.write(enum)

        for iface in interfaces_s:
            f.write(iface)

        f.write("#endif")

    with open(f"{basename}.c", "w") as f:
        f.write(f'/* auto-generated */\n')
        f.write('#include <stdint.h>\n\n')
        f.write('#include "wayland/display.h"\n')
        f.write(f'#include "wayland/proto/{os.path.basename(basename)}.h"\n\n\n')

        for child in root:
            if child.tag == "interface":
                f.write(parse_interface(child, "c")[1])

def main():
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} <path-to-protocol> <output-basename>")
        return

    xml_path = sys.argv[1]
    basename = sys.argv[2]

    parse(xml_path, basename)


main()
