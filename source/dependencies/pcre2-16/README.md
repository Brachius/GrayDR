# PCRE2 16-bit build adapter

The Engine Lab uses the official PCRE2 10.47 source release from:

https://github.com/PCRE2Project/pcre2/releases/tag/pcre2-10.47

The retained source archive is
`Codex/sources/pcre2-10.47.zip`, with locally computed SHA-256:

`D74C183C86C77248AD50017C7F45BAE8F88106A6CCA5D87AD09917E1C6FB0784`

`Engine Lab Tool` generates the generic PCRE2 headers/configuration, builds
only the 16-bit static library with Unicode enabled and JIT disabled, and
fingerprints the complete dependency input set. All Engine Lab qmake projects
receive the generated include/library paths from the tool. Do not manually
copy the library into individual build trees.

PCRE2's upstream license is retained in:

`Codex/sources/pcre2-10.47/LICENCE.md`
