#!/usr/bin/env python3
"""Isolated C ABI draft preview check on the score used in manual testing.

Runs native recognition and rendering only; it does not start the GUI or
modify a project. Uses the Linux release bundle's C ABI by default.
"""

import ctypes
import json
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
LIBRARY = ROOT / "app/build/linux/x64/release/bundle/lib/libnavasync_c.so"
INPUT = ROOT / "example/BachInvention5.jpg"


def main():
    lib = ctypes.CDLL(str(LIBRARY))
    lib.ns_session_create.restype = ctypes.c_void_p
    lib.ns_session_destroy.argtypes = [ctypes.c_void_p]
    lib.ns_session_open.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.ns_session_run.argtypes = [ctypes.c_void_p, ctypes.c_int32, ctypes.c_int32, ctypes.c_int32]
    output_args = [ctypes.c_void_p, ctypes.c_int32, ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p)]
    lib.ns_session_preview_musicxml.argtypes = output_args
    lib.ns_session_render_preview.argtypes = output_args
    lib.ns_session_rendered_page_count.argtypes = [ctypes.c_void_p]
    lib.ns_session_rendered_svg.argtypes = [ctypes.c_void_p, ctypes.c_int32, ctypes.POINTER(ctypes.c_void_p)]
    lib.ns_string_free.argtypes = [ctypes.c_void_p]
    lib.ns_last_error.restype = ctypes.c_char_p

    def check(status, stage):
        if status:
            raise RuntimeError(f"{stage}: {lib.ns_last_error().decode()}")

    def text_result(function, *args):
        pointer = ctypes.c_void_p()
        check(function(*args, ctypes.byref(pointer)), function.__name__)
        try:
            return ctypes.string_at(pointer).decode()
        finally:
            lib.ns_string_free(pointer)

    session = lib.ns_session_create()
    if not session:
        raise RuntimeError("could not create native session")
    try:
        check(lib.ns_session_open(session, str(INPUT).encode()), "open")
        check(lib.ns_session_run(session, 0, 15, 0), "duration")
        request = json.dumps({
            "policy": "draft", "page_width": 2100, "page_height": 2970,
            "scale": 40, "margin_top": 50, "margin_bottom": 50,
            "margin_left": 50, "margin_right": 50, "font": "Leipzig",
            "omission_marks": False, "color_provisional": True,
            "layout": {"measures_per_system": 4, "breaks": [],
                       "system_overrides": {}, "measure_numbers": True},
        }).encode()
        export = json.loads(text_result(lib.ns_session_preview_musicxml, session, -1, request))
        render = json.loads(text_result(lib.ns_session_render_preview, session, -1, request))
        count = lib.ns_session_rendered_page_count(session)
        if export["format"] != "navasync.preview/1" or render["format"] != "navasync.preview_render/1":
            raise RuntimeError("unexpected preview format")
        if count != len(render["manifest"]["pages"]):
            raise RuntimeError("SVG page count differs from manifest")
        for page in range(1, count + 1):
            svg = text_result(lib.ns_session_rendered_svg, session, page)
            if not svg.startswith("<svg"):
                raise RuntimeError(f"page {page} is not SVG")
        print(f"Draft: {export['report']['counts'].get('notes', 0)} notes, "
              f"{len(export['report']['omitted'])} omitted")
        print(f"Render: {count} SVG page(s), {render['report']['mapped_notes']} mapped notes")
        return 0
    finally:
        lib.ns_session_destroy(session)


if __name__ == "__main__":
    raise SystemExit(main())
