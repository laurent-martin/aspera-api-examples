"""Configuration of the samples: parameters, paths of the project, files to transfer, and logs."""

import base64
import json
import logging
import os
import re
import sys
import tempfile

import yaml

# file with the paths of the project, relative to the main folder
PATHS_FILE_REL = 'config/paths.yaml'
# extension of the executables on Windows
EXE_EXTENSION = '.exe'
# section of the configuration file with the name of the default preset of each product
DEFAULT_PRESETS_SECTION = 'default'
# special values of `ascli`: `@<type>:<value>`, only the content of a file is supported here
SPECIAL_VALUE_REGEX = re.compile(r'@[a-z0-9]*:')
FILE_VALUE_PREFIX = '@file:'
# environment variable with the main folder of the repository, optional
DIR_TOP_VAR = 'DIR_TOP'
# values of `misc.level` in the configuration file
LOG_LEVELS = {
    'debug': logging.DEBUG,
    'info': logging.INFO,
    'warning': logging.WARNING,
    'error': logging.ERROR,
}
# end of the names of secrets and personal data (cookie: name and email of the user), case-insensitive
SECRET_NAMES = '(?:assertion|authorization|api_?key|cookie|passphrase|password|private_key|secret|token)'
# content of a JSON string, not empty, with escaped characters
JSON_STRING = r'(?:[^"\\]|\\.)[^"\\]*(?:\\.[^"\\]*)*'
# secrets in logs: each alternative keeps the text around the secret
SECRETS_REGEX = re.compile(
    # JSON: "password": "<secret>"
    rf'("[^"]*{SECRET_NAMES}"\s*:\s*"){JSON_STRING}'
    # JSON, header in transfer spec V2: "key": "Authorization", "value": "<secret>"
    rf'|("key"\s*:\s*"[^"]*{SECRET_NAMES}[^"]*"\s*,\s*"value"\s*:\s*"){JSON_STRING}'
    # same, in the other order
    rf'|("value"\s*:\s*"){JSON_STRING}("\s*,\s*"key"\s*:\s*"[^"]*{SECRET_NAMES}[^"]*")'
    # form parameters: client_secret=<secret>&
    rf'|({SECRET_NAMES}=)[^&\s"]+'
    # XML: <Secret><secret></Secret>
    rf'|(<\w*{SECRET_NAMES}>)[^<]+',
    re.IGNORECASE,
)
# set from the configuration file (misc.show_secrets)
show_secrets = False


class Configuration:
    """
    Configuration of the samples.

    It has the parameters of the configuration file, the files to transfer from the command line, and sets up logs.
    The configuration file is the one of `ascli`: it has one preset (section) for each server.
    """

    def __init__(self):
        """Read the configuration file, and set up logs."""
        global show_secrets
        self._file_list = sys.argv[1:]
        if not self._file_list:
            raise ValueError('Missing arguments: files to transfer')
        self._top_folder = find_top_folder()
        with open(os.path.join(self._top_folder, PATHS_FILE_REL), encoding='utf-8') as paths_file:
            self._paths = yaml.safe_load(paths_file)
        with open(self.get_path('default_config'), encoding='utf-8') as defaults_file:
            self._defaults = yaml.safe_load(defaults_file)
        with open(self.get_path('main_config'), encoding='utf-8') as config_file:
            self._config = yaml.safe_load(config_file)
        # folder where the transfer daemon writes its files
        self.log_folder = tempfile.gettempdir()
        level_name = self.param('misc', 'level')
        if level_name not in LOG_LEVELS:
            raise ValueError(f'Invalid log level: {level_name}')
        show_secrets = self.param_bool('misc', 'show_secrets')
        logging.basicConfig(format='%(levelname)-8s %(message)s', level=LOG_LEVELS[level_name], stream=sys.stderr)
        # `Rest` already logs the HTTP requests
        logging.getLogger('urllib3').setLevel(logging.WARNING)

    def param(self, section, name, default=None):
        """
        Get a parameter from the configuration file, else from the default settings of the samples.

        The parameters of a product are in its default preset of `ascli`, else in the section with its name.

        :param section: product: `server`, `node`, `faspex5`..., or section with settings of the samples
        :param name: name of the parameter, with a dot if it is in a sub-section
        :param default: value if the parameter is not set, else the parameter is mandatory
        :return: value of the parameter
        """
        preset = find_value(self._config, DEFAULT_PRESETS_SECTION, section) or section
        value = find_value(self._config, preset, name)
        if value is None:
            value = find_value(self._defaults, section, name)
        if value is None:
            value = default
        if value is None:
            raise KeyError(f'Configuration parameter not found: {section}.{name}')
        if isinstance(value, str) and SPECIAL_VALUE_REGEX.match(value):
            if not value.startswith(FILE_VALUE_PREFIX):
                raise ValueError(f'Special value not supported: {section}.{name}')
            return read_file(value.removeprefix(FILE_VALUE_PREFIX))
        return value

    def param_bool(self, section, name, default=None):
        """
        Get a boolean parameter from the configuration file, else from the default settings of the samples.

        :param section: product: `server`, `node`, `faspex5`..., or section with settings of the samples
        :param name: name of the parameter, with a dot if it is in a sub-section
        :param default: value if the parameter is not set, else the parameter is mandatory
        :return: value of the parameter
        """
        value = self.param(section, name, default)
        if not isinstance(value, bool):
            raise ValueError(f'Invalid configuration parameter: {section}.{name}')
        return value

    def verify(self, section):
        """
        Tell if the certificate of the server must be verified: yes, unless the preset has the option `insecure`.

        The name of this option of `ascli` is `insecure` or `tls.insecure`, depending on the version.

        :param section: product: `node`, `faspex5`...
        :return: false for development servers with a self-signed certificate
        """
        return not (self.param_bool(section, 'insecure', False) or self.param_bool(section, 'tls.insecure', False))

    def get_path(self, name):
        """
        Get the path of an item of the project, from the paths file.

        On Windows, executables have the extension `.exe`: it is added if needed.

        :param name: name of the item in the paths file
        :return: absolute path of the item, that must exist
        """
        if name not in self._paths:
            raise KeyError(f'Path not found in {PATHS_FILE_REL}: {name}')
        item_path = os.path.join(self._top_folder, self._paths[name])
        if os.path.exists(item_path):
            return item_path
        if os.path.exists(item_path + EXE_EXTENSION):
            return item_path + EXE_EXTENSION
        raise FileNotFoundError(f'File not found: {item_path}')

    def add_sources(self, t_spec, path):
        """
        Add the files to transfer, from the command line arguments, to the transfer spec.

        :param t_spec: transfer spec to modify
        :param path: path of the file list in the transfer spec: `paths` (V1) or `assets.paths` (V2)
        """
        *parents, last = path.split('.')
        node = t_spec
        for key in parents:
            node = node.get(key)
            if not isinstance(node, dict):
                raise ValueError(f'Invalid path in transfer spec: {path}')
        node[last] = [{'source': file} for file in self._file_list]


def find_value(config, section, name):
    """
    Find a value in the content of a configuration file.

    :param config: content of the configuration file
    :param section: name of the section
    :param name: name of the parameter, with a dot if it is in a sub-section
    :return: value, or none if not found
    """
    value = config.get(section)
    for key in name.split('.'):
        if not isinstance(value, dict):
            return None
        value = value.get(key)
    return value


def read_file(path):
    """
    Read a text file, for example a private key.

    :param path: path of the file, `~` is the home folder of the user
    :return: content of the file
    """
    file_path = os.path.expanduser(path)
    if not os.path.isfile(file_path):
        raise FileNotFoundError(f'File not found: {file_path}')
    with open(file_path, encoding='utf-8') as file:
        return file.read()


def find_top_folder():
    """
    Find the main folder of the repository.

    It is the environment variable `DIR_TOP` if set,
    else the first folder containing `config/paths.yaml`, from the current folder up.

    :return: absolute path of the main folder
    """
    top_folder = os.getenv(DIR_TOP_VAR)
    if top_folder:
        top_folder = os.path.abspath(top_folder)
        if not os.path.isdir(top_folder):
            raise NotADirectoryError(f'Folder not found: {top_folder}')
        return top_folder
    folder = os.getcwd()
    while not os.path.isfile(os.path.join(folder, PATHS_FILE_REL)):
        parent = os.path.dirname(folder)
        if parent == folder:
            raise FileNotFoundError(f'Main folder not found: run from inside the repository, or set {DIR_TOP_VAR}')
        folder = parent
    return folder


def mask_secrets(text):
    """
    Hide secrets in text for logs, unless configured to show them.

    :param text: text that may contain secrets
    :return: text with hidden secrets
    """
    if show_secrets:
        return text
    return SECRETS_REGEX.sub(r'\1\2\3\5\6***\4', text)


def log_dump(name, value, level=logging.DEBUG):
    """
    Log a named value: objects are displayed in JSON, and secrets are hidden.

    :param name: name of the value
    :param value: value to log: a string, or an object displayed in JSON
    :param level: log level, debug by default
    """
    if not logging.getLogger().isEnabledFor(level):
        return
    if not isinstance(value, str):
        value = json.dumps(value)
    logging.log(level, '%s: %s', name, mask_secrets(value))


def basic_authorization(username, password):
    """
    Create the value of an HTTP Basic Authorization header.

    :param username: user name
    :param password: password
    :return: header value: `Basic <base64>`
    """
    return f'Basic {base64.b64encode(f"{username}:{password}".encode()).decode()}'
