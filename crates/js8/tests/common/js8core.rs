// Frames and unpacker outputs produced by JS8Core (github.com/JS8Call-improved/JS8Core,
// MIT, commit 3d9fc41) through tools/js8ref (frames, unpack), 2026-12-24. Calls and
// grids are made up (W1BAW, Q-prefix calls, ocean squares HM50 and CK00).

/// A frame: its 12 characters, type and 79 tones.
pub type Sent = (&'static str, u8, &'static str);
/// (mycall, grid, selected, submode, force_identify, force_data, text, frames)
pub type Case = (&'static str, &'static str, &'static str, u8, bool, bool, &'static str, &'static [Sent]);

pub const FRAMES: &[Case] = &[
    ("W1BAW", "HM50", "", 0, false, false, "CQ CQ CQ HM50", &[
        ("3zM0t15kPap0", 3, "4256130610126605262260254170254610144256130037526006701055631446300345044256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "@ALLCALL CQ DX", &[
        ("3zM0t15kP++v", 3, "4256130472542471033603400404346533724256130037526006701055631777771331064256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "@HB HEARTBEAT HM50", &[
        ("3zM0t15kOap0", 3, "4256130275520163021113677665067026244256130037526006701055630446300352344256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "HB CK00", &[
        ("3zM0t15kOu60", 3, "4256130470035314045621561674204757524256130037526006701055630700600322304256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "QA1BC SNR -08", &[
        ("VocUvMCmZHaN", 3, "4256130713327315446031556376075266454256130376246367126146043214427323604256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "QA1BC SNR?", &[
        ("VocUvMCmZG00", 3, "4256130302630226566515731642271301104256130376246367126146043200000316224256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "QA1BC HEARING?", &[
        ("VocUvMCmZGC0", 3, "4256130230101226625415115054435232734256130376246367126146043201400330264256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "QA1BC GRID?", &[
        ("VocUvMCmZGG0", 3, "4256130273766756232204602775676077204256130376246367126146043202000371424256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "QA1BC RR 73", &[
        ("VocUvMCmZHK0", 1, "4256130520305720174665166702712631624256130376246367126146043212400153064256130"),
        ("xiJ+++++++++", 2, "4256130677322253044765560324404557624256130735423777777777777777777262764256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "QA1BC/P SNR +05", &[
        ("VocUvMCmZHba", 3, "4256130152236742671531673220331266774256130376246367126146043214544360304256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "QA1BC/MM SNR -03", &[
        ("BzM0t15kOap0", 1, "4256130300774507151133214655135132214256130137526006701055630446300171644256130"),
        ("JFjVO2OTW+cm", 2, "4256130357123770736221072153127016534256130231755373002303540774660262104256130"),
    ]),
    ("W1BAW/QB", "HM50", "", 0, false, false, "QA1BC HEARTBEAT SNR -12", &[
        ("BzM0t1poyap0", 1, "4256130341534765364642212657735233104256130137526006701636274446300123604256130"),
        ("JFjVO1j0O+je", 2, "4256130702137247065564502477157372374256130231755373001550030775550256544256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "QA1BC MSG HELLO WORLD THIS IS A TEST", &[
        ("VocUvMCmZGa0", 1, "4256130017766343256407016475622016344256130376246367126146043204400174344256130"),
        ("tYuMzodwMXfN", 0, "4256130434106242010375746560472247304256130674270267562477226415127027464256130"),
        ("vqjcjG7+++++", 2, "4256130104466541756003550310755316724256130716455465520077777777777215764256130"),
    ]),
    ("W1BAW", "HM50", "", 1, false, false, "QA1BC MSG HELLO WORLD THIS IS A TEST", &[
        ("VocUvMCmZGa0", 1, "0623541017766343256407016475622016341502364376246367126146043204400174342506413"),
        ("UBXRtAVfQ6bV", 4, "0623541421356366311403644216721241231502364361341336712375132064537457302506413"),
        ("dIsQr0V+++++", 6, "0623541315707076017206664113060163501502364472266326500377777777777607602506413"),
    ]),
    ("W1BAW", "HM50", "", 4, false, false, "QA1BC QUERY MSGS", &[
        ("VocUvMCmZGm0", 3, "0623541010310444572403626746257656011502364376246367126146043206000346042506413"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "QA1BC>QB2DEF HELLO THERE", &[
        ("VocUvMCmZGK0", 1, "4256130305246521242511101571604541254256130376246367126146043202400124124256130"),
        ("Y7aJt2KSpp-w", 0, "4256130110652075433366377477025302334256130420744236702243463637672055424256130"),
        ("zujrLm1+++++", 2, "4256130557350411205267131346463156064256130757055652560017777777777226364256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "@JS8NET HELLO NET", &[
        ("VocUvVGGOty0", 1, "4256130676426657521464777300127602574256130376246367137202030677400110404256130"),
        ("tYuMe0d+++++", 2, "4256130654247210100577311201531257314256130674270265000477777777777204724256130"),
    ]),
    ("W1BAW", "HM50", "QA1BC", 0, false, false, "GOOD MORNING", &[
        ("VocUvMCmZHy0", 1, "4256130011173773760550777273506646034256130376246367126146043217400157304256130"),
        ("zqCJO7++++++", 2, "4256130612450266250331732311043636334256130756414233007777777777777224604256130"),
    ]),
    ("W1BAW", "HM50", "", 0, true, false, "JUST TESTING", &[
        ("u1O8KI0MbvXh", 1, "4256130272473752715462326532634676034256130700130102422002645714153153044256130"),
        ("tgv4++++++++", 2, "4256130012130777563765670545705146374256130675271047777777777777777224324256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, true, "PAYLOAD", &[
        ("-lPK++++++++", 3, "4256130276631703316062200043252425424256130765731247777777777777777373004256130"),
    ]),
    ("W1BAW", "HM50", "", 1, false, false, "HELLO WORLD", &[
        ("UBXRtA7+++++", 7, "0623541221736361564664402510066424011502364361341336712077777777777716402506413"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "W1BAW: QA1BC FB", &[
        ("VocUvMCmZH80", 3, "4256130275173366704353163173552627174256130376246367126146043211000352464256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "QA1BC AGN?", &[
        ("VocUvMCmZHu0", 3, "4256130167453504710245074077574370064256130376246367126146043217000302604256130"),
    ]),
    ("W1BAW", "HM50", "", 0, false, false, "QA1BC  HOW COPY MY SIGNAL", &[
        ("VocUvMCmZHy0", 1, "4256130011173773760550777273506646034256130376246367126146043217400157304256130"),
        ("X+BSV-msiDfn", 0, "4256130766232400550665651563044362214256130417713343776606654155161004704256130"),
        ("x+9O++++++++", 2, "4256130240403665743750122164307111454256130737711307777777777777777247144256130"),
    ]),
];

// (type, frame, data, heartbeat, compound, directed) as JS8Core's unpackers print them
pub const UNPACK: &[(u8, &str, &str)] = &[
    (3, "3zM0t15kPap0", "data|\nhb|3|1|0|W1BAW||HM50\ncompound|0|0|0\ndirected|0"),
    (3, "3zM0t15kP++v", "data|\nhb|3|1|1|W1BAW||\ncompound|0|0|0\ndirected|0"),
    (3, "3zM0t15kOap0", "data|\nhb|3|0|0|W1BAW||HM50\ncompound|0|0|0\ndirected|0"),
    (3, "3zM0t15kOu60", "data|\nhb|3|0|0|W1BAW||CK00\ncompound|0|0|0\ndirected|0"),
    (3, "VocUvMCmZHaN", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|4|W1BAW|3XA1BC| SNR|-08"),
    (3, "VocUvMCmZG00", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|3XA1BC| SNR?"),
    (3, "VocUvMCmZGC0", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|3XA1BC| HEARING?"),
    (3, "VocUvMCmZGG0", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|3XA1BC| GRID?"),
    (1, "VocUvMCmZHK0", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|3XA1BC| RR"),
    (2, "xiJ+++++++++", "data|73\nhb|0|0|0\ncompound|0|0|0\ndirected|0"),
    (3, "VocUvMCmZHba", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|4|W1BAW|3XA1BC/P| SNR|+05"),
    (1, "BzM0t15kOap0", "data|\nhb|0|0|0\ncompound|3|1|18840|W1BAW|| HM50\ndirected|0"),
    (2, "JFjVO2OTW+cm", "data|\nhb|0|0|0\ncompound|4|2|32566|QA1BC/MM|| SNR|-03\ndirected|0"),
    (1, "BzM0t1poyap0", "data|\nhb|0|0|0\ncompound|3|1|18840|W1BAW/QB|| HM50\ndirected|0"),
    (2, "JFjVO1j0O+je", "data|\nhb|0|0|0\ncompound|4|2|32621|QA1BC|| HEARTBEAT SNR|-12\ndirected|0"),
    (1, "VocUvMCmZGa0", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|3XA1BC| MSG"),
    (0, "tYuMzodwMXfN", "data|HELLO WORLD THIS IS A \nhb|0|0|0\ncompound|0|0|0\ndirected|0"),
    (2, "vqjcjG7+++++", "data|TEST 2ZE\nhb|0|0|0\ncompound|0|0|0\ndirected|0"),
    (1, "VocUvMCmZGa0", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|3XA1BC| MSG"),
    (4, "UBXRtAVfQ6bV", "fast|HELLO WORLD THIS IS A "),
    (6, "dIsQr0V+++++", "fast|TEST 2ZE"),
    (3, "VocUvMCmZGm0", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|3XA1BC| QUERY MSGS"),
    (1, "VocUvMCmZGK0", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|3XA1BC|>"),
    (0, "Y7aJt2KSpp-w", "data|QB2DEF HELLO T\nhb|0|0|0\ncompound|0|0|0\ndirected|0"),
    (2, "zujrLm1+++++", "data|HERE FUQ\nhb|0|0|0\ncompound|0|0|0\ndirected|0"),
    (1, "VocUvVGGOty0", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|@JS8NET|  "),
    (2, "tYuMe0d+++++", "data|HELLO NET\nhb|0|0|0\ncompound|0|0|0\ndirected|0"),
    (1, "VocUvMCmZHy0", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|3XA1BC|  "),
    (2, "zqCJO7++++++", "data|GOOD MORNING\nhb|0|0|0\ncompound|0|0|0\ndirected|0"),
    (1, "u1O8KI0MbvXh", "data|W1BAW: JUST \nhb|0|0|0\ncompound|0|0|0\ndirected|0"),
    (2, "tgv4++++++++", "data|TESTING\nhb|0|0|0\ncompound|0|0|0\ndirected|0"),
    (3, "-lPK++++++++", "data|PAYLOAD\nhb|0|0|0\ncompound|0|0|0\ndirected|0"),
    (7, "UBXRtA7+++++", "fast|HELLO WORLD"),
    (3, "VocUvMCmZH80", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|3XA1BC| FB"),
    (3, "VocUvMCmZHu0", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|3XA1BC| AGN?"),
    (1, "VocUvMCmZHy0", "data|\nhb|0|0|0\ncompound|0|0|0\ndirected|3|W1BAW|3XA1BC|  "),
    (0, "X+BSV-msiDfn", "data|HOW COPY MY SI\nhb|0|0|0\ncompound|0|0|0\ndirected|0"),
    (2, "x+9O++++++++", "data|GNAL\nhb|0|0|0\ncompound|0|0|0\ndirected|0"),
];
