# Rapid YAML build adapter

The Engine Lab uses the official Rapid YAML 0.16.0 source at revision:

`f8ac8dd50f4f7916579d55a05ebf9c6488e52670`

Source: https://github.com/biojppm/rapidyaml/releases/tag/v0.16.0

Rapid YAML vendors c4core 0.6.0 source under `ext/c4core.src`. The Engine Lab
Tool builds both source sets into one static C++11 library, fingerprints the
complete dependency input set, and supplies its include/library paths to every
qmake target. Do not copy the library into individual build trees.

Rapid YAML and c4core use the same MIT license and copyright notice. A retained
copy is in `LICENSE.txt`; the release packager includes it as
`LICENSE-rapidyaml-c4core.txt`.
