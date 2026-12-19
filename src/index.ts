import { NitroModules } from 'react-native-nitro-modules'

import type { Fryfish } from './Fryfish.nitro'

export type {
  Analysis,
  AnalysisLimits,
  AnalysisLine,
  ChosenMove,
  Fryfish,
} from './Fryfish.nitro'
export { MAX_LEVEL, MIN_LEVEL } from './levels'

let cached: Fryfish | null | undefined

/**
 * The engine, or null where it is not linked: a build made before the package
 * was added, or a test. Never throws.
 */
export const fryfish = (): Fryfish | null => {
  if (cached !== undefined) return cached
  try {
    cached = NitroModules.createHybridObject<Fryfish>('Fryfish')
  } catch {
    cached = null
  }
  return cached
}
