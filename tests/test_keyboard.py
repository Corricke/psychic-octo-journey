"""The layouts of the PS/2 keyboard, every key of them."""

import re

from octo import PROMPT, VM, utf8
from test_complete import abandon, line
from test_edit import Editor, STATUS

# The keys by the names that QEMU has for them, row by row, as on a European
# keyboard: these have one between Shift and Z, and Enter covers two rows.
KEYS = ["grave_accent", *"1234567890", "minus", "equal",
        *"qwertyuiop", "bracket_left", "bracket_right",
        *"asdfghjkl", "semicolon", "apostrophe", "backslash",
        "less", *"zxcvbnm", "comma", "dot", "slash"]

# What is printed on them: without and with Shift, and in pairs with AltGr
# and with both. After that, the dead keys, without and with AltGr.
LAYOUTS = {
    "us": (r"""`1234567890-= qwertyuiop[] asdfghjkl;'\ \zxcvbnm,./""",
           r"""~!@#$%^&*()_+ QWERTYUIOP{} ASDFGHJKL:"| |ZXCVBNM<>?""",
           "", "", "", ""),
    "us-intl": (r"""`1234567890-= qwertyuiop[] asdfghjkl;'\ \zxcvbnm,./""",
                r"""~!@#$%^&*()_+ QWERTYUIOP{} ASDFGHJKL:"| |ZXCVBNM<>?""",
                "1¡ 2² 3³ 4¤ 5€ 6¼ 7½ 8¾ 9‘ 0’ -¥ =× qä wå eé r® tþ yü uú ií "
                "oó pö [« ]» aá sß dð lø ;¶ '´ \\¬ zæ c© nñ mµ ,ç /¿",
                "1¹ 4£ =÷ qÄ wÅ eÉ tÞ yÜ uÚ iÍ oÓ pÖ aÁ s§ dÐ lØ ;° '¨ \\¦ "
                "zÆ c¢ nÑ ,Ç", "`'~^\"", ""),
    "uk": (r"""`1234567890-= qwertyuiop[] asdfghjkl;'# \zxcvbnm,./""",
           r"""¬!"£$%^&*()_+ QWERTYUIOP{} ASDFGHJKL:@~ |ZXCVBNM<>?""",
           "`¦ 4€ eé uú ií oó aá", "eÉ uÚ iÍ oÓ aÁ", "", ""),
    "de": (r"""^1234567890ß´ qwertzuiopü+ asdfghjklöä# <yxcvbnm,.-""",
           r"""°!"§$%&/()=?` QWERTZUIOPÜ* ASDFGHJKLÖÄ' >YXCVBNM;:_""",
           "2² 3³ 7{ 8[ 9] 0} ß\\ q@ e€ +~ <| mµ", "", "^´`", ""),
    "ch": (r"""§1234567890'^ qwertzuiopü¨ asdfghjklöä$ <yxcvbnm,.-""",
           r"""°+"*ç%&/()=?` QWERTZUIOPè! ASDFGHJKLéà£ >YXCVBNM;:_""",
           "1¦ 2@ 3# 6¬ 7| 8¢ '´ ^~ e€ ü[ ¨] ä{ $} <\\", "", "^¨`", "´~"),
    "fr": (r"""²&é"'(-è_çà)= azertyuiop^$ qsdfghjklmù* <wxcvbn,;:!""",
           # Shift and the first one make nothing: it is left out.
           r"""1234567890°+ AZERTYUIOP¨£ QSDFGHJKLM%µ >WXCVBN?./§""",
           "é~ \"# '{ ([ -| è` _\\ ç^ à@ )] =} e€ $¤", "", "^¨", ""),
    "es": (r"""º1234567890'¡ qwertyuiop`+ asdfghjklñ´ç <zxcvbnm,.-""",
           r"""ª!"·$%&/()=?¿ QWERTYUIOP^* ASDFGHJKLÑ¨Ç >ZXCVBNM;:_""",
           "º\\ 1| 2@ 3# 4~ 6¬ e€ `[ +] ´{ ç}", "", "`´^¨", ""),
    "it": (r"""\1234567890'ì qwertyuiopè+ asdfghjklòàù <zxcvbnm,.-""",
           r"""|!"£$%&/()=?^ QWERTYUIOPé* ASDFGHJKLç°§ >ZXCVBNM;:_""",
           "'` ì~ e€ è[ +] ò@ à#", "è{ +}", "", ""),
}


def shows(v, want):
    v.wait_for(lambda: line(v) == (want, ""), 20)


def check(v, keys, chars, dead):
    """Press keys that should make these characters, a dead one with the
    space bar after it. In portions, to see where something goes wrong."""
    for i in range(0, len(keys), 13):
        some, want = keys[i:i + 13], "".join(chars[i:i + 13])
        for key, char in zip(some, want):
            v.keys(key, *["spc"] * (char in dead), pause=0.02)
        try:
            shows(v, want)
        except AssertionError:
            raise AssertionError(f"{some} made {line(v)}, not {want}") \
                from None
        abandon(v)


def every_key(image, *names):
    with VM(image) as v:
        for name in names:
            normal, shifted, altgr, both, dead, dead_altgr = LAYOUTS[name]
            normal = normal.replace(" ", "")
            shifted = shifted.replace(" ", "")
            assert len(KEYS) == len(normal) == \
                len(shifted) + (name == "fr") == 48
            assert v.cmd("keys " + name).startswith(name + " ")
            check(v, KEYS, normal, dead)
            check(v, ["shift-" + key for key in KEYS[name == "fr":]],
                  shifted, dead)
            where = dict(zip(normal, KEYS))
            for pairs, held in ((altgr, "alt_r-"), (both, "shift-alt_r-")):
                pairs = pairs.split()
                check(v, [held + where[p[0]] for p in pairs],
                      [p[1] for p in pairs], dead_altgr)


def test_every_key_of_us_and_uk(image):
    every_key(image, "us", "uk")


def test_every_key_of_us_intl_and_de(image):
    every_key(image, "us-intl", "de")


def test_every_key_of_ch_and_fr(image):
    every_key(image, "ch", "fr")


def test_every_key_of_es_and_it(image):
    every_key(image, "es", "it")


def test_dead_keys(image):
    """They wait for a letter. What doesn't go with them comes after them."""
    acute, grave, circumflex = "equal", "shift-equal", "grave_accent"   # de
    cases = {
        "de": [([acute, *"aeiou", grave, "a"], "áeiouà"),
               ([acute, "a", acute, "shift-e", grave, "shift-u",
                 circumflex, "o"], "áÉÙô"),
               ([acute, "y", acute, "z"], "źý"),        # these two change places
               ([circumflex, "spc", "spc", circumflex, "backspace", "a"],
                "^ a"),                     # nothing is left of the last one
               (["alt_r-bracket_right", "n"], "~n")],
        "fr": [(["bracket_left", "e", "shift-bracket_left", "i",
                 "alt_r-9", "e", "alt_r-7", "e", "alt_r-2", "n"],
                "êï^e`e~n")],
        "es": [(["apostrophe", "a", "bracket_left", "shift-a", "alt_r-4", "n",
                 "shift-apostrophe", "u"], "áÀ~nü")],
        "it": [(["shift-equal", "e", "alt_r-equal", "n"], "^e~n")],
        "ch": [(["alt_r-equal", "n", "alt_r-minus", "e", "bracket_right", "o"],
                "ñéö")],
        "us-intl": [(["d", "o", "n", "apostrophe", "t", "apostrophe", "c",
                      "shift-apostrophe", "a", "shift-grave_accent", "shift-n",
                      "shift-6", "shift-i"], "don'tçäÑÎ")],
        "uk": [(["grave_accent", "e", "shift-6", "e"], "`e^e")],
    }
    with VM(image) as v:
        for name, tests in cases.items():
            v.cmd("keys " + name)
            for keys, want in tests:
                v.keys(*keys)
                shows(v, want)
                abandon(v)
        # Enter and the arrows come after the accent as well.
        v.cmd("keys de")
        v.keys(*"echo", "spc", acute, "x", acute, acute, "e", circumflex, "2",
               circumflex, "ret")
        v.expect(utf8("\n´x´é^2^\r\n"))
        v.expect(PROMPT)
        v.keys(circumflex, "left", "a")
        v.wait_for(lambda: line(v) == ("a", "^"), 20)
        abandon(v)


def test_caps_lock(image):
    """It is for letters only, and turns Shift around."""
    with VM(image) as v:
        for name in ("us", "de", "fr"):
            normal, shifted, _, _, dead, _ = LAYOUTS[name]
            normal, shifted = normal.replace(" ", ""), shifted.replace(" ", "")
            v.cmd("keys " + name)
            v.keys("caps_lock")
            check(v, KEYS, "".join(c if c in "ßµ" else c.upper()
                                   for c in normal), dead)
            check(v, ["shift-" + key for key in KEYS[name == "fr":]],
                  shifted.lower(), dead)
            v.keys("caps_lock")
        v.cmd("keys de")
        v.keys("caps_lock", "equal", "e", "alt_r-q", "alt_r-m", "caps_lock", "e")
        shows(v, "É@µe")


def test_ctrl_and_alt(image):
    """Ctrl goes by what is printed on a key; Alt alone does nothing."""
    with VM(image) as v:
        v.cmd("keys de")
        v.keys(*"edit", "spc", "a", "ret")
        e = Editor.__new__(Editor)
        e.v = v
        e.says("New file")
        v.keys("a", "alt-b", "ctrl-alt-q", "ctrl-y")            # Ctrl-Z
        assert e.wait(lambda s: "[modified]" not in s[STATUS])[0] == ""
        v.keys("ctrl-z")                                        # Ctrl-Y
        assert e.wait(lambda s: "[modified]" in s[STATUS])[0] == "a@"
        v.keys("ctrl-4")                                        # Ctrl-\
        v.expect("^C")
        v.expect(PROMPT)
        v.cmd("keys fr")
        v.keys("b", "ctrl-q", "q", "ctrl-e", "x")               # Ctrl-A
        shows(v, "abx")
        v.keys("ctrl-semicolon")                                # Ctrl-M
        v.expect("unknown command: abx")
        # A finger that is still on AltGr.
        v.cmd("keys de")
        v.keys(*"echo", "alt_r-spc", "alt_r-q", "alt_r-ret")
        v.expect("\n@\r\n")


def test_choosing_a_layout(image):
    with VM(image) as v:
        def used():
            text = v.cmd("keys")
            names = re.findall(r"^. (\S+) +\S", text, re.M)
            assert sorted(names) == sorted(LAYOUTS), text
            return re.findall(r"^\* (\S+)", text, re.M)

        assert used() == ["us"]
        assert v.cmd("keys de") == "de       Germany, Austria\n"
        assert used() == ["de"]
        for wrong in ("DE", "xx", "de us"):
            assert v.cmd("keys " + wrong) == \
                f"no such keyboard layout: {wrong} (see 'keys')\n"
        assert used() == ["de"]
        # A serial terminal has its own.
        v.send("echo zy\r")
        v.expect("\nzy\r\n")
