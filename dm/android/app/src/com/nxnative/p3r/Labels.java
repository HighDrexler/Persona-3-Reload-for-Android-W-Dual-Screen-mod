package com.nxnative.p3r;

import java.util.Locale;

/** What is printed on a controller's buttons, which of them confirms, and what its key codes mean; the game's buttons follow, and the pictures it shows for them (pads.inc). Pure Java (tests/PadsTest.java).
 *  Android names the codes by the places of an Xbox pad: BUTTON_A is the lower one. A pad with Nintendo's letters (A on the right) sends either that, by place, or the code of the letter printed on it, as the
 *  AYN Thor's own does: until 2026-12-24 the app took those for places too, and every button did what the one across from it should. */
final class Labels {
    static final int AUTO = 0, SWITCH = 1, XBOX = 2, XBOX_PLACES = 3, PLAYSTATION = 4, PLAYSTATION_PLACES = 5;   // Start's choices. ..._PLACES: the game's buttons where the Switch has them, so B or the circle, on the right, confirms
    static final String[] WORDS = {"automatic", "Switch and AYN, A on the right confirms", "Xbox, A at the bottom confirms", "Xbox, B on the right confirms", "PlayStation, \u2715 confirms", "PlayStation, \u25cb confirms"};
    final int kind;      // SWITCH and on
    final int style;     // of the pictures (pads/make_pads.py): 0 the game's own, 1 Xbox, 2 Xbox by place, 3 PlayStation, 4 PlayStation by place
    private final int swap;   // against Pads.key, which goes by place: 0 nothing, 1 A and B change places, 2 X and Y as well
    private Labels(int kind, boolean letters) { this.kind = kind; style = kind - 1; swap = kind == SWITCH ? letters ? 2 : 0 : kind == XBOX || kind == PLAYSTATION ? 1 : 0; }

    /** choice: Start's. learned: what "press the button marked A" found, as "2020:0111=letters 1234:5678=places". */
    static Labels of(int vendor, int product, int choice, String learned) {
        int kind = choice != AUTO ? choice : vendor == 0x057e || vendor == 0x2020 ? SWITCH : vendor == 0x054c ? PLAYSTATION : XBOX;   // Nintendo; AYN's handhelds; Sony. Any other: A confirms and B goes back by their letters, wherever they are
        boolean letters = vendor == 0x2020 && product != 0x0112; String id = id(vendor, product) + "="; for (String s : learned.split(" ")) if (s.startsWith(id)) letters = s.endsWith("letters");
        return new Labels(kind, letters);
    }
    static String id(int vendor, int product) { return String.format(Locale.ROOT, "%04x:%04x", vendor, product); }
    static String learn(String learned, int vendor, int product, boolean letters) { StringBuilder b = new StringBuilder(); for (String s : learned.split(" ")) if (!s.isEmpty() && !s.startsWith(id(vendor, product) + "=")) b.append(s).append(' '); return b.append(id(vendor, product)).append(letters ? "=letters" : "=places").toString(); }
    long game(long b) {
        if (swap > 0) b = b & ~(long) (Pads.A | Pads.B) | (b & Pads.A) << 1 | (b & Pads.B) >> 1;
        return swap > 1 ? b & ~(long) (Pads.X | Pads.Y) | (b & Pads.X) << 1 | (b & Pads.Y) >> 1 : b;
    }
}
