# Data of the unit tests

The unit tests of each language use these files, so that the helper classes behave the same in all languages:

- `vectors.json`: inputs and expected results of the helper functions
- `config/`: paths, configuration file and default settings, `make test` sets `DIR_TOP` to the folder above.
  `executable.exe` is a text file, to test that `get_path` adds the extension `.exe`

`make test` in the folder of a language runs its tests: no server and no configuration file needed.
