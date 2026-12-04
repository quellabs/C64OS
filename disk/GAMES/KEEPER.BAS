' KEEPER.BAS - THE KEEPER'S LIGHT, a text adventure
'
' CD GAMES, LOAD "KEEPER.BAS" and RUN.
'
' The lighthouse on a small island has gone dark, its keeper is missing,
' and a ship is due tonight. Type commands of a word or two: N, S, E, W,
' U, D to move, LOOK, INVENTORY (or I), TAKE LANTERN, EXAMINE DESK,
' UNLOCK DOOR, LIGHT LAMP ... HELP lists the verbs; QUIT gives up.

CONST ROOMS = 11
CONST OBJECTS = 18
CONST CARRIED = -1
CONST HIDDEN = 0
CONST YES = -1         ' true, for flags: NOT YES is 0 (NOT works on the bits)
CONST WRAP = 70        ' longest line the text is wrapped to
CONST DEADLINE = 200   ' turns before the ship reaches the rocks

' Rooms.
CONST JETTY = 1
CONST CLIFF = 2
CONST GARDEN = 3
CONST KITCHEN = 4
CONST BEDROOM = 5
CONST CELLAR = 6
CONST TOWER = 7
CONST WATCH = 8
CONST LAMPROOM = 9
CONST CAVE = 10
CONST BEACH = 11

' Objects.
CONST POT = 1
CONST SMALLKEY = 2
CONST DOOR = 3
CONST LANTERN = 4
CONST RUG = 5
CONST TRAPDOOR = 6
CONST DRAWERS = 7
CONST MATCHES = 8
CONST LOGBOOK = 9
CONST OILCAN = 10
CONST HANDLE = 11
CONST KEEPER = 12
CONST BRASSKEY = 13
CONST HATCH = 14
CONST LAMP = 15
CONST CLOCKWORK = 16
CONST BOAT = 17
CONST DESK = 18

' Object kinds: what TAKE and the room description do with them.
CONST PORTABLE = 0     ' can be taken; listed in the room
CONST SCENERY = 1      ' part of the room's description; stays put
CONST FIXED = 2        ' stays put, but listed in the room

DIM SHARED room_name(1 TO ROOMS) AS STRING
DIM SHARED room_text(1 TO ROOMS) AS STRING
DIM SHARED exits(1 TO ROOMS, 1 TO 6) AS DOUBLE   ' N S E W U D: room, or 0

DIM SHARED obj_name(1 TO OBJECTS) AS STRING      ' as listed: "A STORM LANTERN"
DIM SHARED obj_words(1 TO OBJECTS) AS STRING     ' words the player may use for it
DIM SHARED obj_loc(1 TO OBJECTS) AS DOUBLE       ' room, CARRIED or HIDDEN
DIM SHARED obj_kind(1 TO OBJECTS) AS DOUBLE
DIM SHARED obj_text(1 TO OBJECTS) AS STRING      ' what EXAMINE says

DIM SHARED AS DOUBLE here, turns, done
DIM SHARED AS DOUBLE lantern_lit, door_open, rug_moved
DIM SHARED AS DOUBLE hatch_open, lamp_full, lamp_lit, wound

DIM command AS STRING

setup
intro
describe
DO UNTIL done
    PRINT
    LINE INPUT "> "; command
    obey UCASE(command)
LOOP
END

' --- The island ----------------------------------------------------------
'
' Each room: its name, its description, then its exits N, S, E, W, U, D.

room_data:
DATA "THE JETTY"
DATA "A WEATHERED WOODEN JETTY AT THE FOOT OF THE CLIFFS. YOUR ROWING BOAT BUMPS AGAINST THE PILES. A PATH CLIMBS NORTH, AND A STRIP OF SHINGLE BEACH RUNS WEST."
DATA 2, 0, 0, 11, 0, 0
DATA "THE CLIFF PATH"
DATA "A NARROW PATH ALONG THE CLIFF TOP. THE WIND TUGS AT YOUR COAT. THE KEEPER'S COTTAGE STANDS TO THE NORTH AND THE DARK LIGHTHOUSE TO THE EAST; THE JETTY IS BELOW YOU TO THE SOUTH."
DATA 3, 1, 7, 0, 0, 0
DATA "THE COTTAGE GARDEN"
DATA "A SMALL, TIDY GARDEN INSIDE A LOW STONE WALL. A FLOWERPOT STANDS BESIDE THE COTTAGE DOOR, TO THE NORTH. THE PATH IS SOUTH."
DATA 4, 2, 0, 0, 0, 0
DATA "THE KITCHEN"
DATA "THE COTTAGE KITCHEN: A COLD STOVE, A TABLE SET FOR ONE, AND A BRAIDED RUG ON THE FLOOR. A DOOR LEADS EAST TO THE BEDROOM; THE GARDEN IS SOUTH."
DATA 0, 3, 5, 0, 0, 6
DATA "THE BEDROOM"
DATA "A NARROW BEDROOM. THE BED IS NEATLY MADE AND HAS NOT BEEN SLEPT IN. A CHEST OF DRAWERS STANDS UNDER THE WINDOW. THE KITCHEN IS WEST."
DATA 0, 0, 0, 4, 0, 0
DATA "THE CELLAR"
DATA "A DAMP CELLAR THAT SMELLS OF LAMP OIL. YOUR LANTERN THROWS SHADOWS ACROSS EMPTY SHELVES. A LADDER LEADS UP."
DATA 0, 0, 0, 0, 4, 0
DATA "THE FOOT OF THE TOWER"
DATA "THE BASE OF THE LIGHTHOUSE. SPRAY DRIFTS UP FROM THE ROCKS BELOW. AN IRON STAIR SPIRALS UPWARDS; THE CLIFF PATH IS WEST."
DATA 0, 0, 0, 2, 8, 0
DATA "THE WATCH ROOM"
DATA "THE WATCH ROOM, HALFWAY UP THE TOWER. A DESK FACES THE SEA WINDOW. A HATCH IN THE CEILING LEADS TO THE LAMP ROOM; THE STAIR GOES DOWN."
DATA 0, 0, 0, 0, 9, 7
DATA "THE LAMP ROOM"
DATA "THE TOP OF THE TOWER. THE GREAT GLASS LENS STANDS ON ITS CLOCKWORK TURNTABLE AROUND A BRASS OIL LAMP. FAR OUT IN THE DARK, A SHIP'S LIGHTS ARE MOVING. THE HATCH LEADS DOWN."
DATA 0, 0, 0, 0, 0, 8
DATA "THE SEA CAVE"
DATA "A DRIPPING CAVE UNDER THE CLIFFS. THE TIDE HAS LEFT ROCK POOLS EVERYWHERE, AND THE FLOOR IS SLIPPERY WITH WEED. DAYLIGHT, WHAT IS LEFT OF IT, IS EAST."
DATA 0, 0, 11, 0, 0, 0
DATA "THE BEACH"
DATA "A STRIP OF SHINGLE UNDER THE CLIFFS. THE WAVES DRAG AT THE STONES. A DARK OPENING IN THE CLIFF LIES WEST; THE JETTY IS EAST."
DATA 0, 0, 1, 10, 0, 0

' Each object: as listed, the words for it, where it starts, its kind and
' what EXAMINE says (some objects say more, depending on the game).

object_data:
DATA "A FLOWERPOT", "FLOWERPOT POT FLOWERS MARIGOLDS", 3, 1
DATA "A CLAY POT OF WIND-BATTERED MARIGOLDS."
DATA "A SMALL IRON KEY", "SMALL IRON KEY", 0, 0
DATA "A SMALL IRON KEY, SPOTTED WITH RUST."
DATA "THE COTTAGE DOOR", "COTTAGE DOOR", 3, 1
DATA "A STOUT DOOR, PAINTED GREEN."
DATA "A STORM LANTERN", "STORM LANTERN LIGHT", 4, 0
DATA "A STORM LANTERN WITH A GLASS CHIMNEY. ITS TANK IS FULL."
DATA "A RUG", "BRAIDED RUG MAT", 4, 1
DATA "A RUG OF BRAIDED RAGS."
DATA "AN OPEN TRAPDOOR", "OPEN TRAPDOOR TRAP LADDER", 0, 2
DATA "A SQUARE TRAPDOOR, PROPPED OPEN. A LADDER LEADS DOWN INTO THE DARK."
DATA "A CHEST OF DRAWERS", "CHEST DRAWERS DRAWER", 5, 1
DATA "AN OLD CHEST OF DRAWERS."
DATA "A BOX OF MATCHES", "BOX MATCHES MATCH", 0, 0
DATA "A BOX OF MATCHES, NEARLY FULL. THEY ARE DRY."
DATA "THE KEEPER'S LOGBOOK", "KEEPER'S LOG LOGBOOK BOOK", 5, 0
DATA "A FAT LOGBOOK, ITS PAGES FULL OF NEAT WRITING."
DATA "A CAN OF LAMP OIL", "CAN OIL PARAFFIN", 6, 0
DATA "A HEAVY TIN CAN, FULL OF LAMP OIL."
DATA "AN IRON CRANK HANDLE", "IRON CRANK HANDLE", 10, 0
DATA "AN L-SHAPED IRON HANDLE WITH A SQUARE END."
DATA "THE KEEPER", "KEEPER MAN TOBIAS", 10, 2
DATA "OLD TOBIAS, THE KEEPER, SITS PROPPED AGAINST A ROCK, SOAKED AND SHIVERING. HIS ANKLE IS BADLY TWISTED."
DATA "A BRASS KEY", "BRASS KEY", 0, 0
DATA "A HEAVY BRASS KEY ON A LEATHER THONG."
DATA "THE HATCH", "HATCH CEILING PADLOCK", 8, 1
DATA "A WOODEN HATCH IN THE CEILING."
DATA "THE LAMP", "LAMP BURNER RESERVOIR", 9, 1
DATA "A BIG BRASS OIL LAMP INSIDE THE LENS."
DATA "THE CLOCKWORK", "CLOCKWORK TURNTABLE LENS MECHANISM SOCKET", 9, 1
DATA "THE CLOCKWORK THAT TURNS THE LENS. IT HAS A SQUARE SOCKET FOR A WINDING HANDLE, BUT NO HANDLE."
DATA "YOUR BOAT", "ROWING BOAT", 1, 1
DATA "THE ROWING BOAT YOU CAME OVER IN WITH THE KEEPER'S SUPPLIES. YOU ARE NOT LEAVING YET."
DATA "THE DESK", "DESK NOTE PAPER", 8, 1
DATA "A NOTE IS PINNED TO THE DESK. IT SAYS: 'GONE DOWN TO THE SEA CAVE AT LOW TIDE, TO LOOK FOR THE CRANK HANDLE. BACK BEFORE DARK. - T.'"

' --- Setting up and telling ---------------------------------------------

'
' Reads the island from the DATA above and puts the player on the jetty.
'
SUB setup
    DIM AS DOUBLE r, d, o

    RESTORE room_data
    FOR r = 1 TO ROOMS
        READ room_name(r), room_text(r)
        FOR d = 1 TO 6
            READ exits(r, d)
        NEXT
    NEXT

    RESTORE object_data
    FOR o = 1 TO OBJECTS
        READ obj_name(o), obj_words(o), obj_loc(o), obj_kind(o), obj_text(o)
    NEXT
    here = JETTY
END SUB

'
' Prints the story so far.
'
SUB intro
    CLS
    PRINT "THE KEEPER'S LIGHT"
    PRINT "=================="
    PRINT
    say "EVERY MONTH YOU ROW OUT TO THE LIGHTHOUSE ON SKERRY ISLAND WITH THE KEEPER'S SUPPLIES. TONIGHT, AS DUSK FALLS, THE TOWER IS DARK, NOBODY ANSWERS YOUR SHOUTS, AND FAR OUT TO SEA A SHIP IS MAKING FOR THE ROCKS."
    PRINT
    say "(TYPE HELP IF YOU ARE STUCK.)"
    PRINT
END SUB

'
' Prints text wrapped at word boundaries to WRAP columns.
'
' text: the text, on one line
'
SUB say (text AS STRING)
    DIM rest AS STRING = text
    DIM cut AS DOUBLE

    DO WHILE LEN(rest) > WRAP
        ' Break at the last space that fits; a word too long is cut.
        cut = WRAP + 1
        DO WHILE cut > 1 AND MID(rest, cut, 1) <> " "
            cut -= 1
        LOOP
        IF cut = 1 THEN cut = WRAP + 1
        PRINT RTRIM(LEFT(rest, cut - 1))
        rest = LTRIM(MID(rest, cut, LEN(rest)))
    LOOP
    PRINT rest
END SUB

'
' Describes the room the player is in, with what can be seen there.
'
SUB describe
    PRINT room_name(here)
    say room_text(here) & room_state()

    ' The objects as a list, the last one joined with AND.
    DIM AS STRING seen, last
    DIM o AS DOUBLE
    FOR o = 1 TO OBJECTS
        IF obj_loc(o) = here AND obj_kind(o) <> SCENERY THEN
            IF last <> "" THEN
                IF seen <> "" THEN seen &= ", "
                seen &= last
            END IF
            last = obj_name(o)
        END IF
    NEXT
    IF seen <> "" THEN seen &= " AND "
    IF last <> "" THEN say "YOU CAN SEE " & seen & last & "."
END SUB

'
' What a room's description adds about how things stand now.
'
' returns: text to add, starting with a space; "" if nothing
'
FUNCTION room_state () AS STRING
    IF here = LAMPROOM THEN
        IF lamp_lit THEN RETURN " THE LAMP BURNS BRIGHTLY."
        IF lamp_full THEN RETURN " THE LAMP IS FULL OF OIL, BUT UNLIT."
        RETURN " THE LAMP IS DRY."
    END IF
    IF here = GARDEN AND door_open THEN RETURN " THE DOOR STANDS OPEN."
    IF here = KITCHEN AND rug_moved THEN RETURN " THE RUG IS ROLLED BACK."
    RETURN ""
END FUNCTION

'
' Lists what the player carries.
'
SUB inventory
    DIM o AS DOUBLE
    DIM count AS DOUBLE

    PRINT "YOU ARE CARRYING:"
    FOR o = 1 TO OBJECTS
        IF obj_loc(o) = CARRIED THEN
            IF o = LANTERN AND lantern_lit THEN
                PRINT "  A STORM LANTERN (LIT)"
            ELSE
                PRINT "  "; obj_name(o)
            END IF
            count += 1
        END IF
    NEXT
    IF count = 0 THEN PRINT "  NOTHING AT ALL."
END SUB

'
' Lists the commands.
'
SUB show_help
    say "MOVE WITH N, S, E, W, U AND D (OR GO NORTH, GO UP ...). LOOK DESCRIBES THE PLACE AGAIN; INVENTORY (OR I) SAYS WHAT YOU CARRY."
    say "OTHER VERBS: TAKE, DROP, EXAMINE (OR X), READ, OPEN, UNLOCK, MOVE, LIGHT, FILL, WIND, TALK TO, WAIT AND QUIT."
    say "EXAMINE EVERYTHING: THE KEEPER LEFT CLUES."
END SUB

' --- Understanding the player -------------------------------------------

'
' Carries out one command, and lets time pass if it was one.
'
' text: the command as typed, in capitals
'
SUB obey (text AS STRING)
    DIM words AS STRING = clean(text)
    IF words = "" THEN
        say "PARDON?"
        EXIT SUB
    END IF

    ' A direction on its own, or after GO, moves.
    DIM verb AS STRING = word_at(words, 1)
    DIM d AS DOUBLE = direction(verb)
    IF d = 0 AND (verb = "GO" OR verb = "WALK" OR verb = "CLIMB") THEN
        d = direction(word_at(words, 2))
    END IF
    IF d > 0 THEN
        go d
    ELSE
        act verb, LTRIM(MID(words, LEN(verb) + 1, LEN(words)))
    END IF

    IF NOT done THEN tick
END SUB

'
' The command's words separated by single spaces, without the small words
' that do not change its meaning (THE, AT, WITH ...).
'
' text: the command as typed
' returns: the words that matter
'
FUNCTION clean (text AS STRING) AS STRING
    DIM AS STRING result, word, c
    DIM i AS DOUBLE

    FOR i = 1 TO LEN(text) + 1
        c = MID(text, i, 1)
        IF c = " " OR c = "" OR c = "," OR c = "." OR c = "!" OR c = "?" THEN
            IF word <> "" AND INSTR(" THE A AN AT TO WITH USING ON IN INTO UNDER FROM OF AROUND ", " " & word & " ") = 0 THEN
                result &= " " & word
            END IF
            word = ""
        ELSE
            word &= c
        END IF
    NEXT
    RETURN LTRIM(result)
END FUNCTION

'
' One word of a list of words separated by single spaces.
'
' list: the words
' k: which word, from 1
' returns: the word, or "" if there are fewer
'
FUNCTION word_at (list AS STRING, k AS DOUBLE) AS STRING
    DIM start AS DOUBLE = 1
    DIM i AS DOUBLE
    DIM gap AS DOUBLE

    FOR i = 1 TO k - 1
        gap = INSTR(start, list, " ")
        IF gap = 0 THEN RETURN ""
        start = gap + 1
    NEXT
    gap = INSTR(start, list, " ")
    IF gap = 0 THEN RETURN MID(list, start, LEN(list))
    RETURN MID(list, start, gap - start)
END FUNCTION

'
' The direction a word names.
'
' w: the word
' returns: 1-6 for N, S, E, W, U, D; 0 if it is not a direction
'
FUNCTION direction (w AS STRING) AS DOUBLE
    SELECT CASE w
        CASE "N", "NORTH"
            RETURN 1
        CASE "S", "SOUTH"
            RETURN 2
        CASE "E", "EAST"
            RETURN 3
        CASE "W", "WEST"
            RETURN 4
        CASE "U", "UP", "UPSTAIRS"
            RETURN 5
        CASE "D", "DOWN", "DOWNSTAIRS"
            RETURN 6
    END SELECT
    RETURN 0
END FUNCTION

'
' The object the player means: of those carried or in the room, the one
' whose words match most of the noun's; a match on the noun's first word
' breaks a tie (UNLOCK DOOR WITH KEY means the door).
'
' noun: the words after the verb
' returns: the object, or 0 if none matches
'
FUNCTION find_object (noun AS STRING) AS DOUBLE
    DIM AS DOUBLE o, k, score, best, best_score
    DIM w AS STRING

    FOR o = 1 TO OBJECTS
        IF obj_loc(o) = here OR obj_loc(o) = CARRIED THEN
            score = 0
            k = 1
            w = word_at(noun, 1)
            DO WHILE w <> ""
                IF INSTR(" " & obj_words(o) & " ", " " & w & " ") > 0 THEN
                    score += 2
                    IF k = 1 THEN score += 1
                END IF
                k += 1
                w = word_at(noun, k)
            LOOP
            IF score > best_score THEN
                best = o
                best_score = score
            END IF
        END IF
    NEXT
    RETURN best
END FUNCTION

'
' Whether the player has a given object.
'
' o: the object
' returns: true if it is carried
'
FUNCTION has (o AS DOUBLE) AS DOUBLE
    RETURN obj_loc(o) = CARRIED
END FUNCTION

'
' Carries out a command that is not a move.
'
' verb: its first word
' noun: the words after it
'
SUB act (verb AS STRING, noun AS STRING)
    SELECT CASE verb
        CASE "LOOK", "L"
            IF noun = "" THEN
                describe
            ELSE
                act_on "EXAMINE", noun
            END IF
        CASE "INVENTORY", "INV", "I"
            inventory
        CASE "WAIT", "Z"
            say "TIME PASSES. THE WIND HOWLS ROUND THE TOWER."
        CASE "HELP", "HINT"
            IF noun = "" THEN
                show_help
            ELSE
                act_on "TALK", noun
            END IF
        CASE "QUIT", "Q"
            say "YOU ROW AWAY INTO THE NIGHT, AND THE LIGHTHOUSE STAYS DARK."
            done = YES
        CASE ELSE
            act_on verb, noun
    END SELECT
END SUB

'
' Carries out a command that names an object.
'
' verb: its first word
' noun: the words after it
'
SUB act_on (verb AS STRING, noun AS STRING)
    IF noun = "" THEN
        say "WHAT DO YOU WANT TO " & verb & "?"
        EXIT SUB
    END IF
    DIM o AS DOUBLE = find_object(noun)
    IF o = 0 THEN
        say "YOU SEE NO " & noun & " HERE."
        EXIT SUB
    END IF

    SELECT CASE verb
        CASE "EXAMINE", "X", "SEARCH", "CHECK", "INSPECT"
            examine o
        CASE "READ"
            read_text o
        CASE "TAKE", "GET", "PICK", "GRAB"
            take o
        CASE "DROP", "LEAVE"
            drop o
        CASE "OPEN", "UNLOCK"
            open_object o
        CASE "MOVE", "LIFT", "PULL", "PUSH", "ROLL", "RAISE"
            move_object o
        CASE "LIGHT", "BURN", "IGNITE"
            light o
        CASE "FILL", "POUR", "REFILL"
            fill o
        CASE "WIND", "TURN", "CRANK", "USE", "FIT"
            wind o
        CASE "TALK", "ASK", "SPEAK", "WAKE", "GREET"
            talk o
        CASE ELSE
            say "I DON'T KNOW HOW TO " & verb & " THINGS."
    END SELECT
END SUB

' --- Moving and time ----------------------------------------------------

'
' Moves the player one way, if that way is open.
'
' d: the direction, 1-6
'
SUB go (d AS DOUBLE)
    DIM target AS DOUBLE = exits(here, d)
    DIM why AS STRING = blocked(d, target)
    IF why <> "" THEN
        say why
        EXIT SUB
    END IF
    here = target
    describe
END SUB

'
' Why a way out of the room cannot be taken now.
'
' d: the direction
' target: the room it leads to, or 0
' returns: what stops the player, or "" if nothing does
'
FUNCTION blocked (d AS DOUBLE, target AS DOUBLE) AS STRING
    IF target = 0 OR (target = CELLAR AND NOT rug_moved) THEN
        RETURN "YOU CAN'T GO THAT WAY."
    END IF
    IF target = KITCHEN AND here = GARDEN AND NOT door_open THEN
        RETURN "THE COTTAGE DOOR IS LOCKED."
    END IF
    IF target = LAMPROOM AND NOT hatch_open THEN
        RETURN "THE HATCH ABOVE YOU IS PADLOCKED SHUT."
    END IF
    IF (target = CELLAR OR target = CAVE) AND NOT (has(LANTERN) AND lantern_lit) THEN
        RETURN "IT IS PITCH DARK IN THERE. YOU WOULD NEED A LIGHT."
    END IF
    RETURN ""
END FUNCTION

'
' Lets a turn pass: the ship comes nearer, and at the deadline it strikes.
'
SUB tick
    turns += 1
    SELECT CASE turns
        CASE DEADLINE - 80
            say "FAR OUT TO SEA, THE SHIP'S LIGHTS ARE CREEPING CLOSER TO THE ROCKS."
        CASE DEADLINE - 40
            say "THE SHIP IS MUCH CLOSER NOW. YOU CAN MAKE OUT HER MASTS."
        CASE DEADLINE - 10
            say "OVER THE WIND YOU CAN HEAR THE SHIP'S ENGINES. THERE IS VERY LITTLE TIME LEFT."
        CASE DEADLINE
            PRINT
            say "A TERRIBLE GRINDING CRASH ECHOES ACROSS THE WATER. THE SHIP HAS STRUCK THE ROCKS. THE LIGHT WAS NEVER LIT."
            say "*** THE END ***"
            done = YES
    END SELECT
END SUB

' --- The verbs -----------------------------------------------------------

'
' Looks closely at an object; some reveal what is hidden in or under them.
'
' o: the object
'
SUB examine (o AS DOUBLE)
    SELECT CASE o
        CASE POT
            move_object POT
        CASE DRAWERS
            say obj_text(DRAWERS)
            open_object DRAWERS
        CASE LOGBOOK
            read_text LOGBOOK
        CASE DOOR
            IF door_open THEN say "THE DOOR STANDS OPEN." ELSE say "A STOUT GREEN DOOR. IT IS LOCKED."
        CASE HATCH
            IF hatch_open THEN say "THE HATCH IS OPEN." ELSE say "A WOODEN HATCH, HELD SHUT BY A BRASS PADLOCK."
        CASE LANTERN
            say obj_text(LANTERN)
            IF lantern_lit THEN say "IT IS LIT." ELSE say "IT IS NOT LIT."
        CASE RUG
            IF rug_moved THEN say "THE RUG LIES ROLLED UP AGAINST THE WALL." ELSE say "A RUG OF BRAIDED RAGS. SOMETHING SQUARE MAKES A RIDGE UNDER IT."
        CASE LAMP
            say obj_text(LAMP) & room_state()
        CASE ELSE
            say obj_text(o)
    END SELECT
END SUB

'
' Reads what is written on an object.
'
' o: the object
'
SUB read_text (o AS DOUBLE)
    SELECT CASE o
        CASE LOGBOOK
            say "THE LAST ENTRIES READ:"
            say "'OIL FOR THE LAMP IS LOW. THE NEW CANS ARE IN THE CELLAR, UNDER THE KITCHEN RUG.'"
            say "'MATCHES BACK IN THE BEDROOM DRAWER, WHERE THEY STAY DRY.'"
            say "'LOST THE CRANK HANDLE OFF THE JETTY IN THAT GALE. WITHOUT IT THE LENS WON'T TURN. THE TIDE MAY CARRY IT INTO THE CAVE.'"
        CASE DESK
            say obj_text(DESK)
        CASE ELSE
            say "THERE IS NOTHING WRITTEN ON IT."
    END SELECT
END SUB

'
' Picks up an object.
'
' o: the object
'
SUB take (o AS DOUBLE)
    IF has(o) THEN
        say "YOU ALREADY HAVE IT."
    ELSEIF o = KEEPER THEN
        say "HE IS FAR TOO HEAVY TO CARRY UP THE CLIFF. HELP WILL HAVE TO COME BY BOAT, AND THAT MEANS THE LIGHT."
    ELSEIF obj_kind(o) <> PORTABLE THEN
        say "THAT STAYS WHERE IT IS."
    ELSE
        obj_loc(o) = CARRIED
        say "TAKEN."
    END IF
END SUB

'
' Puts down an object the player carries.
'
' o: the object
'
SUB drop (o AS DOUBLE)
    IF NOT has(o) THEN
        say "YOU DON'T HAVE THAT."
    ELSE
        obj_loc(o) = here
        say "DROPPED."
    END IF
END SUB

'
' Opens something, unlocking it first if the player has its key. A key
' itself opens what it fits in this room.
'
' o: the object
'
SUB open_object (o AS DOUBLE)
    IF o = DOOR OR ((o = SMALLKEY OR o = BRASSKEY) AND here = GARDEN) THEN
        open_door
    ELSEIF o = HATCH OR ((o = SMALLKEY OR o = BRASSKEY) AND here = WATCH) THEN
        open_hatch
    ELSEIF o = DRAWERS THEN
        IF obj_loc(MATCHES) = HIDDEN THEN
            obj_loc(MATCHES) = here
            say "YOU PULL OPEN THE TOP DRAWER. INSIDE IS A BOX OF MATCHES."
        ELSE
            say "THE DRAWERS HOLD NOTHING ELSE OF USE: SOCKS, MOSTLY."
        END IF
    ELSEIF o = LOGBOOK THEN
        read_text LOGBOOK
    ELSEIF o = TRAPDOOR THEN
        say "IT IS ALREADY OPEN."
    ELSE
        say "YOU CAN'T OPEN THAT."
    END IF
END SUB

'
' Unlocks and opens the cottage door, if the player has its key.
'
SUB open_door
    IF door_open THEN
        say "THE DOOR IS ALREADY OPEN."
    ELSEIF has(SMALLKEY) THEN
        door_open = YES
        say "THE SMALL KEY TURNS STIFFLY IN THE LOCK, AND THE DOOR SWINGS OPEN."
    ELSE
        say "THE DOOR IS LOCKED. KEEPERS ARE CAREFUL PEOPLE, BUT THEY DO LOSE KEYS: THERE MAY BE A SPARE NEARBY."
    END IF
END SUB

'
' Unlocks and opens the hatch to the lamp room, if the player has its key.
'
SUB open_hatch
    IF hatch_open THEN
        say "THE HATCH IS ALREADY OPEN."
    ELSEIF has(BRASSKEY) THEN
        hatch_open = YES
        say "THE BRASS KEY OPENS THE PADLOCK. YOU PUSH THE HATCH UP AND OVER."
    ELSEIF has(SMALLKEY) THEN
        say "THE SMALL KEY DOES NOT FIT THE PADLOCK."
    ELSE
        say "THE HATCH IS HELD SHUT BY A BRASS PADLOCK."
    END IF
END SUB

'
' Moves or lifts an object, which may uncover something.
'
' o: the object
'
SUB move_object (o AS DOUBLE)
    IF o = POT THEN
        say obj_text(POT)
        IF obj_loc(SMALLKEY) = HIDDEN THEN
            obj_loc(SMALLKEY) = here
            say "YOU TIP IT BACK. UNDERNEATH LIES A SMALL IRON KEY."
        END IF
    ELSEIF o = RUG AND NOT rug_moved THEN
        rug_moved = YES
        obj_loc(TRAPDOOR) = KITCHEN
        say "YOU ROLL BACK THE RUG. BENEATH IT IS A TRAPDOOR, PROPPED OPEN, WITH A LADDER LEADING DOWN INTO THE DARK."
    ELSEIF obj_kind(o) = PORTABLE THEN
        say "YOU MOVE IT ABOUT A BIT. NOTHING HAPPENS."
    ELSE
        say "IT WON'T BUDGE."
    END IF
END SUB

'
' Lights the lantern or the lamp with the matches. LIGHT MATCHES lights
' the lamp in the lamp room, else the lantern.
'
' what: the object
'
SUB light (what AS DOUBLE)
    DIM o AS DOUBLE = what
    IF o = MATCHES THEN
        IF here = LAMPROOM THEN o = LAMP ELSE o = LANTERN
    END IF

    IF o <> LANTERN AND o <> LAMP THEN
        say "THAT WON'T BURN."
    ELSEIF obj_loc(o) <> here AND NOT has(o) THEN
        say "YOU SEE NOTHING HERE TO LIGHT."
    ELSEIF NOT has(MATCHES) THEN
        say "YOU HAVE NOTHING TO LIGHT IT WITH."
    ELSEIF o = LANTERN THEN
        IF lantern_lit THEN
            say "IT IS ALREADY LIT."
        ELSE
            lantern_lit = YES
            say "THE WICK CATCHES, AND THE LANTERN GLOWS WARM AND YELLOW."
        END IF
    ELSE
        light_lamp
    END IF
END SUB

'
' Lights the great lamp, if it has oil.
'
SUB light_lamp
    IF lamp_lit THEN
        say "IT IS ALREADY BURNING."
    ELSEIF NOT lamp_full THEN
        say "YOU STRIKE A MATCH, BUT THE WICK IS DRY. THE LAMP NEEDS OIL."
    ELSE
        lamp_lit = YES
        say "THE WICK FLARES, AND THE LENS GATHERS THE FLAME INTO A BLAZING BEAM."
        IF NOT wound THEN say "BUT THE LENS STANDS STILL, AND THE BEAM POINTS ONLY AT THE EMPTY SEA BEHIND THE ISLAND."
        check_win
    END IF
END SUB

'
' Fills the lamp from the can of oil.
'
' o: the object
'
SUB fill (o AS DOUBLE)
    IF o = LANTERN THEN
        say "THE LANTERN'S TANK IS ALREADY FULL."
    ELSEIF o <> LAMP AND o <> OILCAN THEN
        say "YOU CAN'T FILL THAT."
    ELSEIF here <> LAMPROOM THEN
        say "THERE IS NOTHING HERE THAT NEEDS OIL."
    ELSEIF NOT has(OILCAN) THEN
        say "YOU HAVE NO OIL."
    ELSEIF lamp_full THEN
        say "THE LAMP IS ALREADY FULL."
    ELSE
        lamp_full = YES
        say "YOU POUR THE OIL INTO THE LAMP'S RESERVOIR UNTIL IT IS BRIMMING."
    END IF
END SUB

'
' Winds the clockwork that turns the lens, with the crank handle.
'
' o: the object
'
SUB wind (o AS DOUBLE)
    IF o <> CLOCKWORK AND o <> HANDLE AND o <> LAMP THEN
        say "NOTHING HAPPENS."
    ELSEIF here <> LAMPROOM THEN
        say "THERE IS NOTHING HERE TO WIND."
    ELSEIF NOT has(HANDLE) THEN
        say "THE CLOCKWORK HAS A SQUARE SOCKET, BUT YOU HAVE NOTHING TO TURN IT WITH."
    ELSEIF wound THEN
        say "IT IS WOUND, AND TICKING STEADILY."
    ELSE
        wound = YES
        say "YOU FIT THE HANDLE INTO THE SOCKET AND WIND. WITH A DEEP TICKING, THE GREAT LENS BEGINS TO TURN."
        check_win
    END IF
END SUB

'
' Talks to the keeper, who hands over the key to the lamp room.
'
' o: the object
'
SUB talk (o AS DOUBLE)
    IF o <> KEEPER THEN
        say "THERE IS NO ANSWER."
    ELSEIF obj_loc(BRASSKEY) = HIDDEN THEN
        obj_loc(BRASSKEY) = CARRIED
        say "TOBIAS GRIPS YOUR ARM. 'THANK GOD. I SLIPPED ON THE WEED AND CAN'T STAND. THE LIGHT - IS IT DARK? THEN LISTEN.'"
        say "'TAKE MY KEY: IT OPENS THE HATCH TO THE LAMP ROOM. FILL THE LAMP, LIGHT IT, AND WIND THE CLOCKWORK, OR THE BEAM WON'T TURN. THE HANDLE IS THERE BY THE POOL - I FOUND IT JUST BEFORE I FELL.'"
        say "HE PRESSES A BRASS KEY INTO YOUR HAND."
    ELSE
        say "'NEVER MIND ME,' SAYS TOBIAS. 'THE LIGHT! FILL IT, LIGHT IT, WIND IT. GO!'"
    END IF
END SUB

'
' Ends the game if the lamp burns and the lens turns.
'
SUB check_win
    IF NOT (lamp_lit AND wound) THEN EXIT SUB

    PRINT
    say "THE BEAM SWINGS OUT ACROSS THE WATER, ROUND AND ROUND, AS IT HAS EVERY NIGHT FOR A HUNDRED YEARS."
    say "OUT IN THE DARK, THE SHIP'S LIGHTS HESITATE ... AND TURN AWAY FROM THE ROCKS, OUT INTO OPEN WATER."
    say "AT DAWN A LIFEBOAT FETCHES TOBIAS FROM HIS CAVE. HE ASKS FOR HIS LOGBOOK BEFORE HE ASKS FOR A DOCTOR."
    PRINT
    say "*** YOU HAVE KEPT THE LIGHT, IN " & turns + 1 & " TURNS. ***"
    done = YES
END SUB
