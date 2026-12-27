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
# environment variable with the main folder of the repository, optional
DIR_TOP_VAR = 'DIR_TOP'
# values of `misc.level` in the configuration file
LOG_LEVELS = {
    'debug': logging.DEBUG,
    'info': logging.INFO,
    'warning': logging.WARNING,
    'error': logging.ERROR,
}
# end of the names of secrets, case-insensitive
SECRET_NAMES = '(?:assertion|authorization|api_?key|passphrase|password|private_key|secret|token)'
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
        with open(self.get_path('main_config'), encoding='utf-8') as config_file:
            self._config = yaml.safe_load(config_file)
        # folder where the transfer daemon writes its files
        self.log_folder = tempfile.gettempdir()
        level_name = self.param('misc', 'level', 'info')
        if level_name not in LOG_LEVELS:
            raise ValueError(f'Invalid log level: {level_name}')
        show_secrets = self.param('misc', 'show_secrets', False)
        logging.basicConfig(format='%(levelname)-8s %(message)s', level=LOG_LEVELS[level_name], stream=sys.stderr)
        # `Rest` already logs the HTTP requests
        logging.getLogger('urllib3').setLevel(logging.WARNING)

    def param(self, section, name, default=None):
        """
        Get a parameter from the configuration file.

        :param section: section in the configuration file
        :param name: name of the parameter in the section
        :param default: value if the parameter is not set, else the parameter is mandatory
        :return: value of the parameter
        """
        value = (self._config.get(section) or {}).get(name)
        if value is None:
            value = default
        if value is None:
            raise KeyError(f'Configuration parameter not found: {section}.{name}')
        return value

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
