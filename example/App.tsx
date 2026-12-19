import { useEffect, useState } from 'react'
import { ScrollView, Text } from 'react-native'

import { check, type Outcome } from './check'

/** Runs the checks, shows them, and tells listen.mjs when CI is waiting. */
export const App = () => {
  const [outcomes, setOutcomes] = useState<Outcome[]>([])

  useEffect(() => {
    check().then((all) => {
      setOutcomes(all)
      fetch('http://localhost:8199', {
        method: 'POST',
        body: JSON.stringify(all),
      }).catch(() => {}) // nobody listens outside CI
    })
  }, [])

  return (
    <ScrollView contentContainerStyle={{ padding: 24, paddingTop: 80, gap: 12 }}>
      <Text style={{ fontSize: 24 }}>
        {!outcomes.length
          ? 'Thinking'
          : outcomes.every((o) => o.ok)
            ? 'All passed'
            : 'Failed'}
      </Text>
      {outcomes.map((o) => (
        <Text key={o.name}>{`${o.ok ? 'ok' : 'FAIL'}  ${o.name}  ${o.detail}`}</Text>
      ))}
    </ScrollView>
  )
}
