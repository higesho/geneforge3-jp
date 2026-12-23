"""Hook points of Geneforge 3.exe (Steam build) for gen_hooks.py."""
PATTERNS = [
    ('tok_count', 0x44e470, 0x44e4e0),   # script token estimate: byte classes
    ('res_start', 0x41fb70, 0x41fc5a),   # start-up resolution handling
    ('text_width', 0x45b230, 0x45b2b8),  # text width: byte string -> wide -> GetTextExtentPoint32W
    ('text_draw', 0x45b2c0, 0x45b4a9),   # text drawing: byte string -> wide -> DrawTextW
    ('sprintf', 0x45fc8f, 0x45fce9),     # the exe's own sprintf
]
VALUES = [
    ('tok_class', 'tok_count', 'at', 0x44e4a5),
    ('tok_digit', 'tok_count', 'at', 0x44e4ad),
    ('tok_other', 'tok_count', 'at', 0x44e4b4),
    ('tok_letter', 'tok_count', 'at', 0x44e4d5),
    ('res_setting', 'res_start', 'abs', 0x4f00cc),
    ('res_keep', 'res_start', 'at', 0x41fbff),
    ('res_keep_back', 'res_start', 'at', 0x41fc09),
    ('res_done', 'res_start', 'at', 0x41fc4b),
    ('width_end', 'text_width', 'at', 0x45b2b7),
    ('text_width', 'text_width', 'start', 0x45b230),
    ('text_draw', 'text_draw', 'start', 0x45b2c0),
    ('draw_end', 'text_draw', 'at', 0x45b4a8),
    ('sprintf', 'sprintf', 'start', 0x45fc8f),
]
