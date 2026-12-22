//! Callsign prefix to continent and DXCC entity.
//!
//! A spot is filtered by continent and marked "needed" by DXCC entity, so
//! a spotted call has to be turned into a continent and an entity code.
//! This holds a built-in table of callsign prefixes with the continent
//! and (where a prefix belongs to exactly one entity) the ADIF DXCC
//! entity code. A lookup takes the part of a call that says where the
//! station is and finds the longest prefix of the table that starts it.
//!
//! The table is a cross-reference of callsign prefix blocks: which block
//! is allocated to which country, and which continent and ADIF DXCC code
//! that country has. These are facts, built from the public ARRL DXCC
//! List prefix cross-reference and the ITU international callsign prefix
//! allocation (<https://www.itu.int/en/ITU-R/terrestrial/fmd/Pages/call_sign_series.aspx>),
//! with the ADIF 3.1.8 DXCC entity codes (<https://adif.org/318/ADIF_318.htm>),
//! all read 2026-12-21 and typed in; no file is copied (see
//! `docs/PROVENANCE.md`). It covers the common prefix blocks, not every
//! rare exception; a call whose prefix is not in the table resolves to
//! `None`, so a filter never wrongly keeps or drops it and it is never
//! wrongly marked needed. A DXCC code of 0 means the continent is known
//! but the prefix spans more than one entity (so it is not used for
//! "needed").

/// One of the seven continents. The discriminants are the bit positions
/// of the continent filter mask.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(u8)]
pub enum Continent {
    /// North America.
    Na = 0,
    /// South America.
    Sa = 1,
    /// Europe.
    Eu = 2,
    /// Africa.
    Af = 3,
    /// Asia.
    As = 4,
    /// Oceania.
    Oc = 5,
    /// Antarctica.
    An = 6,
}

/// Number of continents.
pub const CONTINENTS: usize = 7;

impl Continent {
    /// The bit of this continent in a filter mask.
    pub fn bit(self) -> u8 {
        1u8 << (self as u8)
    }

    /// The two-letter code ("NA", "EU", ...).
    pub fn code(self) -> &'static [u8; 2] {
        match self {
            Continent::Na => b"NA",
            Continent::Sa => b"SA",
            Continent::Eu => b"EU",
            Continent::Af => b"AF",
            Continent::As => b"AS",
            Continent::Oc => b"OC",
            Continent::An => b"AN",
        }
    }
}

/// What a call resolves to.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Loc {
    pub continent: Continent,
    /// ADIF DXCC entity code, or 0 when the prefix spans several entities.
    pub dxcc: u16,
}

use Continent::{Af, An, As, Eu, Na, Oc, Sa};

/// (prefix, continent, DXCC code). Order does not matter: the lookup takes
/// the longest prefix that matches, so a longer block (e.g. `KH6`) wins
/// over a shorter one (`K`).
const TABLE: &[(&[u8], Continent, u16)] = &[
    // --- United States and its territories ---
    (b"K", Na, 291),
    (b"W", Na, 291),
    (b"N", Na, 291),
    (b"AA", Na, 291),
    (b"AB", Na, 291),
    (b"AC", Na, 291),
    (b"AD", Na, 291),
    (b"AE", Na, 291),
    (b"AF", Na, 291),
    (b"AG", Na, 291),
    (b"AI", Na, 291),
    (b"AJ", Na, 291),
    (b"AK", Na, 291),
    (b"KL", Na, 6),   // Alaska
    (b"AL", Na, 6),
    (b"NL", Na, 6),
    (b"WL", Na, 6),
    (b"KP4", Na, 202), // Puerto Rico
    (b"NP4", Na, 202),
    (b"WP4", Na, 202),
    (b"KP3", Na, 202),
    (b"KP2", Na, 285), // US Virgin Is
    (b"NP2", Na, 285),
    (b"WP2", Na, 285),
    (b"KP1", Na, 182), // Navassa
    (b"KP5", Na, 43),  // Desecheo
    (b"KG4", Na, 105), // Guantanamo Bay
    (b"KH6", Oc, 110), // Hawaii
    (b"KH7", Oc, 110),
    (b"NH6", Oc, 110),
    (b"NH7", Oc, 110),
    (b"WH6", Oc, 110),
    (b"WH7", Oc, 110),
    (b"AH6", Oc, 110),
    (b"AH7", Oc, 110),
    (b"KH0", Oc, 166), // Mariana Is
    (b"AH0", Oc, 166),
    (b"NH0", Oc, 166),
    (b"WH0", Oc, 166),
    (b"KH2", Oc, 103), // Guam
    (b"AH2", Oc, 103),
    (b"NH2", Oc, 103),
    (b"WH2", Oc, 103),
    (b"KH8", Oc, 9),   // American Samoa
    (b"KH9", Oc, 297), // Wake
    (b"KH1", Oc, 20),  // Baker & Howland
    (b"KH3", Oc, 123), // Johnston
    (b"KH4", Oc, 174), // Midway
    (b"KH5", Oc, 197), // Palmyra & Jarvis
    (b"KC4", An, 13),  // Antarctica (US research)
    // --- Canada and North America ---
    (b"VE", Na, 1),
    (b"VA", Na, 1),
    (b"VO", Na, 1),
    (b"VY", Na, 1),
    (b"CY0", Na, 211), // Sable I.
    (b"CY9", Na, 252), // St. Paul I.
    (b"XE", Na, 50),   // Mexico
    (b"XF", Na, 50),
    (b"4A", Na, 50),
    (b"6D", Na, 50),
    (b"XF4", Na, 204), // Revillagigedo
    // --- Caribbean & Central America ---
    (b"CO", Na, 70),  // Cuba
    (b"CM", Na, 70),
    (b"C6", Na, 60),  // Bahamas
    (b"8P", Na, 62),  // Barbados
    (b"V3", Na, 66),  // Belize
    (b"HR", Na, 80),  // Honduras
    (b"HP", Na, 88),  // Panama
    (b"HQ", Na, 80),  // Honduras
    (b"TG", Na, 76),  // Guatemala
    (b"TI", Na, 308), // Costa Rica
    (b"YS", Na, 74),  // El Salvador
    (b"YN", Na, 86),  // Nicaragua
    (b"HI", Na, 72),  // Dominican Republic
    (b"HH", Na, 78),  // Haiti
    (b"J3", Na, 77),  // Grenada
    (b"J6", Na, 97),  // St. Lucia
    (b"J7", Na, 95),  // Dominica
    (b"J8", Na, 98),  // St. Vincent
    (b"V4", Na, 249), // St. Kitts & Nevis
    (b"VP2", Na, 0),  // Anguilla/Montserrat/BVI (split)
    (b"VP5", Na, 89), // Turks & Caicos
    (b"VP9", Na, 64), // Bermuda
    (b"ZF", Na, 69),  // Cayman Is
    (b"FG", Na, 79),  // Guadeloupe
    (b"FM", Na, 84),  // Martinique
    (b"FS", Na, 213), // St. Martin
    (b"PJ", Na, 0),   // Dutch Caribbean (split)
    (b"6Y", Na, 82),  // Jamaica
    (b"9Y", Na, 90),  // Trinidad & Tobago
    (b"V2", Na, 94),  // Antigua & Barbuda
    // --- South America ---
    (b"PY", Sa, 108), // Brazil
    (b"PP", Sa, 108),
    (b"PR", Sa, 108),
    (b"PS", Sa, 108),
    (b"PT", Sa, 108),
    (b"PU", Sa, 108),
    (b"PV", Sa, 108),
    (b"PW", Sa, 108),
    (b"ZZ", Sa, 108),
    (b"PY0F", Sa, 56), // Fernando de Noronha
    (b"LU", Sa, 100),  // Argentina
    (b"CE", Sa, 112),  // Chile
    (b"CA", Sa, 112),
    (b"CB", Sa, 112),
    (b"CC", Sa, 112),
    (b"CE0", Sa, 0),   // Chilean islands (split)
    (b"HK", Sa, 116),  // Colombia
    (b"HJ", Sa, 116),
    (b"HC", Sa, 120),  // Ecuador
    (b"HD", Sa, 120),
    (b"HC8", Sa, 71),  // Galapagos
    (b"OA", Sa, 136),  // Peru
    (b"CP", Sa, 104),  // Bolivia
    (b"CX", Sa, 144), // Uruguay
    (b"ZP", Sa, 132),  // Paraguay
    (b"YV", Sa, 148),  // Venezuela
    (b"YW", Sa, 148),
    (b"8R", Sa, 129),  // Guyana
    (b"PZ", Sa, 140),  // Suriname
    (b"FY", Sa, 63),   // French Guiana
    // --- Europe ---
    (b"G", Eu, 223),  // England
    (b"M", Eu, 223),
    (b"2E", Eu, 223),
    (b"GM", Eu, 279), // Scotland
    (b"MM", Eu, 279),
    (b"2M", Eu, 279),
    (b"GW", Eu, 294), // Wales
    (b"MW", Eu, 294),
    (b"2W", Eu, 294),
    (b"GI", Eu, 265), // Northern Ireland
    (b"MI", Eu, 265),
    (b"GD", Eu, 114), // Isle of Man
    (b"MD", Eu, 114),
    (b"GJ", Eu, 122), // Jersey
    (b"MJ", Eu, 122),
    (b"GU", Eu, 106), // Guernsey
    (b"MU", Eu, 106),
    (b"EI", Eu, 245), // Ireland
    (b"EJ", Eu, 245),
    (b"DL", Eu, 230), // Germany
    (b"DA", Eu, 230),
    (b"DB", Eu, 230),
    (b"DC", Eu, 230),
    (b"DD", Eu, 230),
    (b"DF", Eu, 230),
    (b"DG", Eu, 230),
    (b"DH", Eu, 230),
    (b"DJ", Eu, 230),
    (b"DK", Eu, 230),
    (b"DM", Eu, 230),
    (b"DO", Eu, 230),
    (b"DP", Eu, 230),
    (b"DQ", Eu, 230),
    (b"DR", Eu, 230),
    (b"F", Eu, 227),  // France
    (b"TM", Eu, 227),
    (b"I", Eu, 248),  // Italy
    (b"IK", Eu, 248),
    (b"IZ", Eu, 248),
    (b"IS", Eu, 225), // Sardinia
    (b"EA", Eu, 281), // Spain
    (b"EB", Eu, 281),
    (b"EC", Eu, 281),
    (b"ED", Eu, 281),
    (b"EA6", Eu, 21),  // Balearic Is
    (b"EA8", Af, 29),  // Canary Is
    (b"EA9", Af, 32),  // Ceuta & Melilla
    (b"CT", Eu, 272),  // Portugal
    (b"CU", Eu, 149),  // Azores
    (b"CT3", Af, 256), // Madeira
    (b"CT9", Af, 256),
    (b"PA", Eu, 263),  // Netherlands
    (b"PB", Eu, 263),
    (b"PC", Eu, 263),
    (b"PD", Eu, 263),
    (b"PE", Eu, 263),
    (b"PF", Eu, 263),
    (b"PG", Eu, 263),
    (b"PH", Eu, 263),
    (b"ON", Eu, 209),  // Belgium
    (b"OO", Eu, 209),
    (b"OT", Eu, 209),
    (b"LX", Eu, 254),  // Luxembourg
    (b"HB9", Eu, 287), // Switzerland
    (b"HB0", Eu, 251), // Liechtenstein
    (b"OE", Eu, 206),  // Austria
    (b"OK", Eu, 503),  // Czech Republic
    (b"OL", Eu, 503),
    (b"OM", Eu, 504),  // Slovak Republic
    (b"SP", Eu, 269),  // Poland
    (b"SN", Eu, 269),
    (b"SQ", Eu, 269),
    (b"HA", Eu, 239),  // Hungary
    (b"HG", Eu, 239),
    (b"OH", Eu, 224),  // Finland
    (b"OF", Eu, 224),
    (b"OH0", Eu, 5),   // Aland Is
    (b"OJ0", Eu, 167), // Market Reef
    (b"SM", Eu, 284),  // Sweden
    (b"SA", Eu, 284),
    (b"SK", Eu, 284),
    (b"LA", Eu, 266),  // Norway
    (b"LB", Eu, 266),
    (b"LN", Eu, 266),
    (b"OZ", Eu, 221),  // Denmark
    (b"OU", Eu, 221),
    (b"OV", Eu, 221),
    (b"OX", Na, 237),  // Greenland
    (b"OY", Eu, 222),  // Faroe Is
    (b"TF", Eu, 242),  // Iceland
    (b"EA", Eu, 281),
    (b"LY", Eu, 146),  // Lithuania
    (b"YL", Eu, 145),  // Latvia
    (b"ES", Eu, 52),   // Estonia
    (b"UA", Eu, 54),   // European Russia
    (b"UB", Eu, 54),
    (b"UC", Eu, 54),
    (b"UD", Eu, 54),
    (b"RA", Eu, 54),
    (b"RK", Eu, 54),
    (b"RN", Eu, 54),
    (b"RU", Eu, 54),
    (b"RV", Eu, 54),
    (b"RW", Eu, 54),
    (b"RX", Eu, 54),
    (b"RZ", Eu, 54),
    (b"R", Eu, 54),
    (b"UA9", As, 15),  // Asiatic Russia
    (b"UA0", As, 15),
    (b"RA9", As, 15),
    (b"RA0", As, 15),
    (b"R9", As, 15),
    (b"R0", As, 15),
    (b"UR", Eu, 288),  // Ukraine
    (b"US", Eu, 288),
    (b"UT", Eu, 288),
    (b"UU", Eu, 288),
    (b"UW", Eu, 288),
    (b"UX", Eu, 288),
    (b"EU", Eu, 27),   // Belarus
    (b"EV", Eu, 27),
    (b"EW", Eu, 27),
    (b"LZ", Eu, 212),  // Bulgaria
    (b"YO", Eu, 275),  // Romania
    (b"YP", Eu, 275),
    (b"YR", Eu, 275),
    (b"YT", Eu, 296),  // Serbia
    (b"YU", Eu, 296),
    (b"9A", Eu, 497),  // Croatia
    (b"S5", Eu, 499),  // Slovenia
    (b"T7", Eu, 278),  // San Marino
    (b"SV", Eu, 236),  // Greece
    (b"SW", Eu, 236),
    (b"SX", Eu, 236),
    (b"SZ", Eu, 236),
    (b"SV5", Eu, 45),  // Dodecanese
    (b"SV9", Eu, 40),  // Crete
    (b"SY", Eu, 180),  // Mount Athos
    (b"9H", Eu, 257),  // Malta
    (b"ZA", Eu, 7),    // Albania
    (b"Z3", Eu, 502),  // North Macedonia
    (b"Z6", Eu, 522),  // Kosovo
    (b"E7", Eu, 501),  // Bosnia-Herzegovina
    (b"4O", Eu, 514),  // Montenegro
    (b"TK", Eu, 214),  // Corsica
    (b"3A", Eu, 260),  // Monaco
    // --- Asia ---
    (b"JA", As, 339),  // Japan
    (b"JD1", Oc, 0),   // Ogasawara / Minami Torishima (two entities)
    (b"JE", As, 339),
    (b"JF", As, 339),
    (b"JG", As, 339),
    (b"JH", As, 339),
    (b"JI", As, 339),
    (b"JJ", As, 339),
    (b"JK", As, 339),
    (b"JL", As, 339),
    (b"JM", As, 339),
    (b"JN", As, 339),
    (b"JO", As, 339),
    (b"JP", As, 339),
    (b"JQ", As, 339),
    (b"JR", As, 339),
    (b"JS", As, 339),
    (b"7J", As, 339),
    (b"7K", As, 339),
    (b"7L", As, 339),
    (b"7M", As, 339),
    (b"7N", As, 339),
    (b"8J", As, 339),
    (b"HL", As, 137),  // South Korea
    (b"DS", As, 137),
    (b"DT", As, 137),
    (b"6K", As, 137),
    (b"6L", As, 137),
    (b"6M", As, 137),
    (b"BY", As, 318),  // China
    (b"BA", As, 318),
    (b"BG", As, 318),
    (b"BD", As, 318),
    (b"BH", As, 318),
    (b"BV", As, 386),  // Taiwan
    (b"VR2", As, 321), // Hong Kong
    (b"XX9", As, 152), // Macao
    (b"VU", As, 324),  // India
    (b"VU4", As, 11),  // Andaman & Nicobar
    (b"VU7", As, 142), // Lakshadweep
    (b"AP", As, 372), // Pakistan
    (b"S2", As, 305),  // Bangladesh
    (b"4S", As, 315),  // Sri Lanka
    (b"8Q", As, 159),  // Maldives
    (b"A4", As, 370),  // Oman
    (b"A6", As, 391),  // United Arab Emirates
    (b"A7", As, 376),  // Qatar
    (b"A9", As, 304),  // Bahrain
    (b"HZ", As, 378),  // Saudi Arabia
    (b"7Z", As, 378),
    (b"YK", As, 384),  // Syria
    (b"YI", As, 333),  // Iraq
    (b"EP", As, 330),  // Iran
    (b"EQ", As, 330),
    (b"4X", As, 336),  // Israel
    (b"4Z", As, 336),
    (b"JY", As, 342),  // Jordan
    (b"OD", As, 354),  // Lebanon
    (b"TA", As, 390),  // Turkey (Asia; whole country treated AS)
    (b"YM", As, 390),
    (b"9K", As, 348),  // Kuwait
    (b"HS", As, 387),  // Thailand
    (b"E2", As, 387),
    (b"XV", As, 293),  // Vietnam
    (b"XW", As, 143),  // Laos
    (b"XU", As, 312),  // Cambodia
    (b"9M2", As, 299), // West Malaysia
    (b"9M6", Oc, 46),  // East Malaysia (OC)
    (b"9V", As, 381),  // Singapore
    (b"YB", Oc, 327),  // Indonesia (OC)
    (b"YC", Oc, 327),
    (b"YD", Oc, 327),
    (b"DU", Oc, 375),  // Philippines (OC)
    (b"DV", Oc, 375),
    (b"DW", Oc, 375),
    (b"DX", Oc, 375),
    (b"DZ", Oc, 375),
    (b"UN", As, 130),  // Kazakhstan
    (b"EX", As, 135),  // Kyrgyzstan
    (b"EY", As, 262),  // Tajikistan
    (b"EZ", As, 280),  // Turkmenistan
    (b"UK", As, 292),  // Uzbekistan
    (b"4J", As, 18),   // Azerbaijan
    (b"4K", As, 18),
    (b"EK", As, 14),   // Armenia
    (b"4L", As, 75),   // Georgia
    (b"JT", As, 363),  // Mongolia
    (b"XZ", As, 309),  // Myanmar
    (b"9N", As, 369),  // Nepal
    (b"A5", As, 306),  // Bhutan
    // --- Africa ---
    (b"ZS", Af, 462),  // South Africa
    (b"ZR", Af, 462),
    (b"ZT", Af, 462),
    (b"ZU", Af, 462),
    (b"5R", Af, 438),  // Madagascar
    (b"5H", Af, 470),  // Tanzania
    (b"5Z", Af, 430),  // Kenya
    (b"5X", Af, 286),  // Uganda
    (b"9J", Af, 482),  // Zambia
    (b"Z2", Af, 452),  // Zimbabwe
    (b"C9", Af, 181),  // Mozambique
    (b"V5", Af, 464),  // Namibia
    (b"A2", Af, 402),  // Botswana
    (b"7P", Af, 432),  // Lesotho
    (b"3DA", Af, 468), // Eswatini
    (b"SU", Af, 478),  // Egypt
    (b"5A", Af, 436),  // Libya
    (b"7X", Af, 400),  // Algeria
    (b"CN", Af, 446),  // Morocco
    (b"3V", Af, 474),  // Tunisia
    (b"ST", Af, 466),  // Sudan
    (b"ET", Af, 53),   // Ethiopia
    (b"5N", Af, 450),  // Nigeria
    (b"9G", Af, 424),  // Ghana
    (b"TU", Af, 428),  // Cote d'Ivoire
    (b"TY", Af, 416),  // Benin
    (b"TZ", Af, 442),  // Mali
    (b"6W", Af, 456),  // Senegal
    (b"D4", Af, 409),  // Cape Verde
    (b"C5", Af, 422),  // The Gambia
    (b"J5", Af, 109),  // Guinea-Bissau
    (b"9L", Af, 458),  // Sierra Leone
    (b"EL", Af, 434),  // Liberia
    (b"5U", Af, 187),  // Niger
    (b"TT", Af, 410),  // Chad
    (b"TL", Af, 408),  // Central African Rep
    (b"TR", Af, 420),  // Gabon
    (b"TN", Af, 412),  // Congo
    (b"9Q", Af, 414),  // DR Congo
    (b"D2", Af, 401),  // Angola
    (b"TJ", Af, 406),  // Cameroon
    (b"3C", Af, 49),   // Equatorial Guinea
    (b"9X", Af, 454),  // Rwanda
    (b"9U", Af, 404),  // Burundi
    (b"5V", Af, 483),  // Togo
    (b"XT", Af, 480),  // Burkina Faso
    (b"3B8", Af, 165), // Mauritius
    (b"3B9", Af, 207), // Rodrigues
    (b"FR", Af, 453),  // Reunion
    (b"S7", Af, 379),  // Seychelles
    (b"5T", Af, 444),  // Mauritania
    // --- Oceania ---
    (b"VK", Oc, 150),  // Australia
    (b"AX", Oc, 150),
    (b"VK9", Oc, 0),   // Australian islands (split)
    (b"VK0", An, 0),   // Heard/Macquarie (split; treated AN)
    (b"ZL", Oc, 170),  // New Zealand
    (b"ZK", Oc, 170),
    (b"ZM", Oc, 170),
    (b"E5", Oc, 0),    // Cook Is (split N/S)
    (b"3D2", Oc, 176), // Fiji
    (b"5W", Oc, 190),  // Samoa
    (b"A3", Oc, 160),  // Tonga
    (b"KH8", Oc, 9),
    (b"FO", Oc, 175),  // French Polynesia
    (b"FK", Oc, 162),  // New Caledonia
    (b"FW", Oc, 298),  // Wallis & Futuna
    (b"YJ", Oc, 158),  // Vanuatu
    (b"H4", Oc, 185),  // Solomon Is
    (b"P2", Oc, 163),  // Papua New Guinea
    (b"T2", Oc, 282),  // Tuvalu
    (b"T3", Oc, 0),    // Kiribati (split)
    (b"T30", Oc, 301), // Western Kiribati
    (b"V6", Oc, 173),  // Micronesia
    (b"V7", Oc, 168),  // Marshall Is
    (b"C2", Oc, 157),  // Nauru
    (b"KH2", Oc, 103),
    (b"ZK3", Oc, 270), // Tokelau
    (b"E6", Oc, 188),  // Niue
    (b"A3", Oc, 160),
    // --- Antarctica ---
    (b"KC4", An, 13),
    (b"DP0", An, 13),
    (b"DP1", An, 13),
    (b"RI1AN", An, 13),
];

/// Longest call accepted.
pub const MAX_CALL: usize = 20;

/// Why a call could not be turned into a location prefix.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum SplitError {
    /// Empty, too long, or a bad character.
    BadCall,
    /// `/MM` or `/AM`: maritime or aeronautical mobile, no entity.
    Mobile,
    /// Nothing is left after dropping the suffix modifiers.
    Empty,
}

fn is_modifier(p: &[u8]) -> bool {
    matches!(
        p,
        b"P" | b"M" | b"A" | b"B" | b"R" | b"QRP" | b"QRPP" | b"LH" | b"BCN" | b"J"
    )
}

/// The part of a call that says where the station is, upper-cased into
/// `out`, returning its length. `/P`, `/M` and the like are dropped;
/// `VE3/W1XYZ` and `W1XYZ/KH6` give the shorter part; `W1XYZ/6` keeps the
/// base call (the digit changes the area, not the continent).
pub fn location_prefix(call: &[u8], out: &mut [u8; MAX_CALL]) -> Result<usize, SplitError> {
    if call.is_empty() || call.len() > MAX_CALL {
        return Err(SplitError::BadCall);
    }
    // Upper-case and check.
    let mut up = [0u8; MAX_CALL];
    for (d, &b) in up.iter_mut().zip(call) {
        if !(b.is_ascii_alphanumeric() || b == b'/') {
            return Err(SplitError::BadCall);
        }
        *d = b.to_ascii_uppercase();
    }
    let up = up.get(..call.len()).ok_or(SplitError::BadCall)?;

    // Split on '/'.
    let mut parts: [&[u8]; 4] = [b""; 4];
    let mut n = 0usize;
    for part in up.split(|&b| b == b'/').filter(|p| !p.is_empty()) {
        if n >= parts.len() {
            // Too many parts: a malformed call; use the first part only.
            break;
        }
        if let Some(slot) = parts.get_mut(n) {
            *slot = part;
            n += 1;
        }
    }
    if n == 0 {
        return Err(SplitError::Empty);
    }
    let parts = parts.get(..n).ok_or(SplitError::Empty)?;

    // Maritime or aeronautical mobile: no entity.
    if parts.iter().any(|p| *p == b"MM" || *p == b"AM") {
        return Err(SplitError::Mobile);
    }

    // Drop pure modifier parts (but never the only part).
    let mut kept: [&[u8]; 4] = [b""; 4];
    let mut k = 0usize;
    for &p in parts {
        if is_modifier(p) {
            continue;
        }
        if let Some(slot) = kept.get_mut(k) {
            *slot = p;
            k += 1;
        }
    }
    let chosen: &[u8] = if k == 0 {
        // All parts were modifiers: fall back to the first part.
        parts.first().copied().unwrap_or(b"")
    } else if k == 1 {
        kept.first().copied().unwrap_or(b"")
    } else {
        // Two real parts. A lone digit changes the call area: keep the
        // other part. Otherwise the shorter part is the DX location.
        let a = kept.first().copied().unwrap_or(b"");
        let b = kept.get(1).copied().unwrap_or(b"");
        if a.len() == 1 && a.iter().all(u8::is_ascii_digit) {
            b
        } else if b.len() == 1 && b.iter().all(u8::is_ascii_digit) {
            a
        } else if b.len() < a.len() {
            b
        } else {
            a
        }
    };
    if chosen.is_empty() {
        return Err(SplitError::Empty);
    }
    let len = chosen.len().min(MAX_CALL);
    for (d, &s) in out.iter_mut().zip(chosen.iter().take(len)) {
        *d = s;
    }
    Ok(len)
}

/// Longest table prefix that starts `token`.
fn match_token(token: &[u8]) -> Option<Loc> {
    let mut best: Option<(&[u8], Continent, u16)> = None;
    for &(p, cont, dxcc) in TABLE {
        if token.len() >= p.len()
            && token.get(..p.len()) == Some(p)
            && best.is_none_or(|(bp, _, _)| p.len() > bp.len())
        {
            best = Some((p, cont, dxcc));
        }
    }
    best.map(|(_, continent, dxcc)| Loc { continent, dxcc })
}

/// Resolve a call to its continent and DXCC entity, or `None` when the
/// call is not usable (maritime/aeronautical mobile, malformed) or its
/// prefix is not in the table.
pub fn lookup(call: &[u8]) -> Option<Loc> {
    let mut buf = [0u8; MAX_CALL];
    let len = location_prefix(call, &mut buf).ok()?;
    let token = buf.get(..len)?;
    match_token(token)
}
