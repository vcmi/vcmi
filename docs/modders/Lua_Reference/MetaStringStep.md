# MetaStringStep

One step of building a MetaString. Without `token`, appends the text of `textID`, the raw string `raw`, or a line break if `lineBreak` is set. With `token`, replaces its first occurrence in the text built so far by the text of `textID`, the number `number`, or the raw string `raw`.

### token

Token to replace, such as `%DAMAGE` or `%d`. Empty for an append.

- type: `string`

### textID

Text ID to append or to replace the token with.

- type: `string`

### raw

Untranslated string to append or to replace the token with, such as a number range.

- type: `string`

### number

Number to replace the token with.

- type: `integer?`

### lineBreak

Appends a line break.

- type: `boolean`
