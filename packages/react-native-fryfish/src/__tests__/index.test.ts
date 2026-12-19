import { beforeEach, expect, mock, test } from 'bun:test'

const create = mock((): object => ({}))
mock.module('react-native-nitro-modules', () => ({
  NitroModules: { createHybridObject: create },
}))

// Its own copy for each test: the module remembers its first answer.
let copy = 0
const load = async (): Promise<typeof import('../index')> =>
  import(`../index?copy=${copy++}`)

beforeEach(() => create.mockClear())

test('is made once, on the first call', async () => {
  const { fryfish } = await load()
  expect(create).not.toHaveBeenCalled()
  const engine = fryfish()
  expect(engine).not.toBeNull()
  expect(fryfish()).toBe(engine)
  expect(create).toHaveBeenCalledTimes(1)
})

test('is null, and never throws, in a build without it', async () => {
  create.mockImplementation(() => {
    throw new Error('not linked')
  })
  const { fryfish } = await load()
  expect(fryfish()).toBeNull()
  expect(fryfish()).toBeNull()
  expect(create).toHaveBeenCalledTimes(1)
})
