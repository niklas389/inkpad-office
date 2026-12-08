#!/usr/bin/env python3
"""Generate the toolbar icons (48x48 SVG, stroked). Fallbacks for the device
theme icons (see themeicons.cpp), black on transparent."""
import os
D = {
 'back':      '<path d="M30 10 L16 24 L30 38"/>',
 'prev':      '<path d="M28 12 L16 24 L28 36"/>',
 'next':      '<path d="M20 12 L32 24 L20 36"/>',
 'undo':      '<path d="M14 18 H30 a10 10 0 0 1 0 20 H20"/><path d="M20 11 L13 18 L20 25"/>',
 'redo':      '<path d="M34 18 H18 a10 10 0 0 0 0 20 H28"/><path d="M28 11 L35 18 L28 25"/>',
 'addpage':   '<path d="M12 6 H28 L36 14 V42 H12 Z"/><path d="M24 20 V34 M17 27 H31"/>',
 'ballpoint': '<path d="M34 8 L40 14 L18 36 L10 38 L12 30 Z"/><path d="M30 12 L36 18"/>',
 'fineliner': '<path d="M36 8 L40 12 L16 36 L11 37 L12 32 Z"/>',
 'pencil':    '<path d="M34 8 L40 14 L18 36 L10 38 L12 30 Z"/><path d="M12 30 L18 36"/><path d="M30 12 L36 18"/>',
 'marker':    '<path d="M30 8 L40 18 L22 36 L12 26 Z"/><path d="M12 26 L8 38 L22 36"/>',
 'highlighter':'<path d="M28 8 L40 20 L24 34 L14 24 Z"/><path d="M14 24 L10 34 L18 36 L24 34"/><path d="M6 42 H42" stroke-width="5" opacity="0.5"/>',
 'calligraphy':'<path d="M24 6 L34 22 L24 42 L14 22 Z"/><path d="M24 22 V42"/><circle cx="24" cy="22" r="2"/>',
 'erase':     '<path d="M8 30 L26 12 L40 26 L26 40 H16 Z"/><path d="M18 20 L32 34"/><path d="M26 40 H42"/>',
 'erasearea': '<path d="M14 32 L28 18 L38 28 L28 38 H20 Z"/><circle cx="18" cy="16" r="10" stroke-dasharray="4 4"/>',
 'lasso':     '<ellipse cx="24" cy="18" rx="16" ry="10" stroke-dasharray="5 4"/><path d="M14 26 Q10 34 18 36 Q22 37 20 42"/>',
 'refresh':   '<path d="M38 20 A15 15 0 0 0 10 18"/><path d="M38 8 V20 H26"/><path d="M10 28 A15 15 0 0 0 38 30"/><path d="M10 40 V28 H22"/>',
 'template':  '<path d="M10 6 H38 V42 H10 Z"/><path d="M10 16 H38 M10 24 H38 M10 32 H38 M18 6 V42"/>',
 'export':    '<path d="M12 6 H28 L36 14 V42 H12 Z"/><path d="M24 36 V18 M17 25 L24 18 L31 25"/>',
 'trash':     '<path d="M8 12 H40 M18 12 V7 H30 V12"/><path d="M12 12 L14 42 H34 L36 12"/><path d="M20 18 V36 M28 18 V36"/>',
 'fit':       '<path d="M8 18 V8 H18 M30 8 H40 V18 M40 30 V40 H30 M18 40 H8 V30"/>',
 'folder':    '<path d="M6 12 H18 L22 16 H42 V38 H6 Z"/>',
 'notebook':  '<path d="M12 6 H32 L38 12 V42 H12 Z"/><path d="M32 6 V12 H38"/>',
 'move':      '<path d="M6 12 H18 L22 16 H42 V38 H6 Z"/><path d="M16 27 H32 M26 21 L32 27 L26 33"/>',
 'home':      '<path d="M6 24 L24 8 L42 24"/><path d="M11 20 V40 H20 V29 H28 V40 H37 V20"/>',
 'library':   '<path d="M8 8 H18 V40 H8 Z M22 8 H32 V40 H22 Z"/><path d="M34 10 L42 8 L46 38 L38 40 Z"/>',
}
here = os.path.dirname(os.path.abspath(__file__))
for name, body in D.items():
    for suffix, col in (('', '#000000'),):
        svg = ('<svg xmlns="http://www.w3.org/2000/svg" width="48" height="48" viewBox="0 0 48 48" fill="none" '
               f'stroke="{col}" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round">{body}</svg>\n')
        with open(os.path.join(here, name + suffix + '.svg'), 'w') as f: f.write(svg)
print(len(D), 'icons')
