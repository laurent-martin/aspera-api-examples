# Data of the unit tests

The unit tests of each language use these files, so that the helper classes behave the same in all languages:

- `vectors.json`: inputs and expected results of the helper functions
- `config/`: paths and configuration file, `make test` sets `DIR_TOP` to this folder

`make test` in the folder of a language runs its tests: no server and no configuration file needed.
