// The numbers of the search that only games can tell. Its own games move them, all
// together (tools/tune.sh): never one by hand, for they lean on each other, and
// again after a change to the network, whose centipawns they are in.
//   NUMBER(name, value, lowest, highest, step)

// How much less a late move is searched, in 1024ths of a half move: a part that is
// always there, one that grows with depth and move number, then what each sign adds
// or takes away.
NUMBER(QUIET_REDUCTION, 1327, 0, 2048, 140)
NUMBER(QUIET_REDUCTION_GROWTH, 568, 256, 788, 40)
NUMBER(NOISY_REDUCTION, 21, -614, 1228, 160)
NUMBER(NOISY_REDUCTION_GROWTH, 370, 170, 570, 30)
NUMBER(REDUCE_OFF_LINE, 476, 0, 2560, 200)
NUMBER(REDUCE_CUT, 383, 0, 3072, 250)
NUMBER(REDUCE_WORSENING, 936, 0, 2560, 200)
NUMBER(REDUCE_AFTER_CAPTURE, 860, 0, 2560, 250)
NUMBER(SPARE_LINE, 556, 0, 2560, 200)
NUMBER(SPARE_CHECK, 1152, 0, 2560, 250)
NUMBER(SPARE_KILLER, 1093, 0, 2560, 280)
NUMBER(QUIET_HISTORY_PLY, 7778, 3500, 20000, 1000)
NUMBER(NOISY_HISTORY_PLY, 10658, 3000, 20000, 1100)
// When the reduced look finds more than was hoped, by how much to look deeper still.
NUMBER(LOOK_DEEPER, 39, 5, 120, 9)

// Positions that need no move to be judged. So far ahead, for each half move left,
// up to a depth; so far behind; ahead enough to let them move twice, how much less
// deep that is searched, in hundredths of a half move, and from which depth it is
// looked at again; a capture that wins by far.
NUMBER(AHEAD, 77, 25, 130, 7)
NUMBER(AHEAD_DEPTH, 5, 4, 14, 2)
NUMBER(BEHIND, 104, 40, 400, 36)
NUMBER(BEHIND_GROWTH, 129, 60, 400, 32)
NUMBER(TWICE, 95, 0, 260, 28)
NUMBER(TWICE_GROWTH, 13, 0, 40, 4)
NUMBER(TWICE_AHEAD, 172, 70, 400, 24)
NUMBER(TWICE_LESS, 403, 300, 900, 50)
NUMBER(TWICE_LESS_GROWTH, 19, 0, 60, 5)
NUMBER(TWICE_CHECKED, 16, 8, 24, 2)
NUMBER(CAPTURE_WINS, 207, 70, 300, 20)
NUMBER(CAPTURE_WINS_IMPROVING, 36, 0, 120, 14)

// Moves not worth a search: too late in the list (in hundredths of a move), too far
// behind to matter, bad every other time, losing too much.
NUMBER(LATE, 567, 100, 1000, 90)
NUMBER(LATE_GROWTH, 180, 40, 260, 14)
NUMBER(QUIET_HOPE, -9, -40, 220, 16)
NUMBER(QUIET_HOPE_GROWTH, 28, 25, 170, 10)
NUMBER(HISTORY_DEPTH, 8208, 4000, 40000, 2600)
NUMBER(BAD_HISTORY, 3316, 1500, 12000, 700)
NUMBER(QUIET_LOSS, 33, 8, 50, 4)
NUMBER(NOISY_LOSS, 92, 40, 200, 13)
NUMBER(CAPTURE_HOPE, 97, 30, 300, 22)
NUMBER(CAPTURE_LOSS, 11, 0, 140, 14)

// The only good move: how much worse the others have to be, in fifths of a
// centipawn for each half move left, and when it deserves two half moves more.
NUMBER(ONLY_MOVE, 10, 2, 24, 2)
NUMBER(ONLY_MOVE_ON_LINE, 11, 3, 30, 2)
NUMBER(ONLY_MOVE_TWICE, 12, 2, 60, 4)

// How fast it learns: moves, and by how much the network is wrong.
NUMBER(LEARN, 308, 60, 400, 26)
NUMBER(LEARN_LESS, 38, 0, 300, 30)
NUMBER(LEARN_MOST, 2305, 600, 5000, 260)
NUMBER(CORRECTION_PART, 25, 10, 50, 3)
NUMBER(CORRECTION_DELAY, 11, 3, 20, 2)

// The first window around the last score of a line.
NUMBER(WINDOW, 16, 5, 30, 3)
