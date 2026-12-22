import type { HybridObject } from 'react-native-nitro-modules'

/** A move the engine chose for a level, and what it saw. */
export interface ChosenMove {
  /** UCI, e.g. `e2e4` or `e7e8q`. */
  uci: string
  /** Centipawns, for the side that moves: +100 wins half of the games. */
  score: number
  /** Moves to a forced mate: positive when the side that moves mates. Absent otherwise. */
  mate?: number
  depth: number
  nodes: number
  ms: number
}

/** Where an analysis ends: at the first of the limits it reaches. */
export interface AnalysisLimits {
  /** How many of the best moves get a line, 1 to 10. Default 1. */
  lines?: number
  /** Positions to look at. The same number gives the same answer on every phone. Default 3,000,000. */
  nodes?: number
  /** A ceiling in milliseconds, for slow phones. Default 4000. */
  ms?: number
  /**
   * For a long series nobody waits for one by one, such as a game being
   * reviewed: works on the slow cores of the phone, where the same answer takes
   * about twice the time and a quarter of the energy. Leave room in `ms`.
   * Default false.
   */
  background?: boolean
  /**
   * Choose among these moves only, in UCI: what else was good, or what is wrong
   * with one of them. Asked right after an analysis of the same position it
   * starts from what that one learnt, and 5,000 `nodes` say as much as 20,000
   * from nothing. A move that is not legal rejects. Default all of them.
   */
  among?: string[]
}

export interface AnalysisLine {
  /** The line in UCI, its first move being the one it recommends. */
  moves: string[]
  /** Centipawns, for the side that moves: +100 wins half of the games. */
  score: number
  /** Moves to a forced mate: positive when the side that moves mates. Absent otherwise. */
  mate?: number
}

export interface Analysis {
  /** Best first. Empty when the game is over. */
  lines: AnalysisLine[]
  depth: number
  nodes: number
  ms: number
}

/**
 * A chess engine on its own thread. It never blocks JS, uses no network, and
 * answers one question at a time, in order.
 *
 * A game is a starting FEN and the UCI moves played since, so repetitions count.
 * A question about a game that is not legal rejects.
 */
export interface Fryfish extends HybridObject<{ ios: 'c++'; android: 'c++' }> {
  /**
   * A move as a player of `level` (100 to 3100) makes it. The same game, level
   * and seed give the same move. Undefined when the game is over.
   */
  chooseMove(
    fen: string,
    moves: string[],
    level: number,
    seed: number
  ): Promise<ChosenMove | undefined>
  /** What the engine really thinks of the position, at full strength. */
  analyze(
    fen: string,
    moves: string[],
    limits?: AnalysisLimits
  ): Promise<Analysis>
  /**
   * Cuts short the running question and the waiting ones. Each still answers,
   * with what it has: cut short at once, that is any legal move.
   */
  stop(): void
  /** Frees the engine's memory (about 20 MB). The next question takes it back. */
  release(): void
}
