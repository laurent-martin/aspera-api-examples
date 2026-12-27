"""Unit tests of the helper functions, with the data shared by all languages: app/test."""

import json
import os
import sys
import tempfile
import unittest
from unittest import mock

from utils.configuration import Configuration, basic_authorization, mask_secrets, read_file
from utils.transfer_client import ascp_level, read_port_file, transfer_spec_from_setup

# main folder of the tests
DIR_TOP = os.environ['DIR_TOP']

with open(os.path.join(DIR_TOP, 'vectors.json'), encoding='utf-8') as file:
    VECTORS = json.load(file)


def configuration(files):
    """
    Create a configuration with the configuration file of the tests.

    :param files: files to transfer
    :return: configuration
    """
    with mock.patch.object(sys, 'argv', ['test', *files]):
        return Configuration()


def add_sources(files, t_spec, path):
    """
    Add files to a transfer spec.

    :param files: files to transfer
    :param t_spec: transfer spec to modify
    :param path: path of the file list in the transfer spec
    :return: transfer spec
    """
    configuration(files).add_sources(t_spec, path)
    return t_spec


class TestUtils(unittest.TestCase):
    """Unit tests of the helper functions."""

    def check(self, vector, function, *args):
        """
        Check the result or the error of a function.

        :param vector: test data with `expected` or `error`: start of the error message
        :param function: function to test
        :param args: parameters of the function
        """
        with self.subTest(vector.get('name')):
            if 'error' in vector:
                with self.assertRaises((RuntimeError, ValueError, KeyError, OSError)) as context:
                    function(*args)
                self.assertTrue(str(context.exception.args[0]).startswith(vector['error']), context.exception)
            else:
                self.assertEqual(function(*args), vector['expected'])

    def test_mask_secrets(self):
        for vector in VECTORS['mask_secrets']:
            self.check(vector, mask_secrets, vector['input'])

    def test_basic_authorization(self):
        for vector in VECTORS['basic_authorization']:
            self.check(vector, basic_authorization, vector['username'], vector['password'])

    def test_missing_arguments(self):
        with self.assertRaisesRegex(ValueError, 'Missing arguments: files to transfer'):
            configuration([])

    def test_add_sources(self):
        for vector in VECTORS['add_sources']:
            self.check(vector, add_sources, vector['files'], vector['t_spec'], vector['path'])

    def test_param(self):
        config = configuration(['file'])
        for vector in VECTORS['param']:
            self.check(vector, config.param, vector['section'], vector['name'], vector.get('default'))
        for vector in VECTORS['param_bool']:
            self.check(vector, config.param_bool, vector['section'], vector['name'], vector['default'])

    def test_verify(self):
        config = configuration(['file'])
        for vector in VECTORS['verify']:
            self.check(vector, config.verify, vector['section'])

    def test_read_file(self):
        config = configuration(['file'])
        for vector in VECTORS['read_file']:
            content = read_file(config.get_path(vector['path_name']))
            self.assertTrue(content.startswith(vector['expected_start']))

    def test_get_path(self):
        config = configuration(['file'])
        for vector in VECTORS['get_path']:
            if 'expected_end' in vector:
                self.assertTrue(config.get_path(vector['name']).endswith(vector['expected_end']))
            else:
                self.check(vector, config.get_path, vector['name'])

    def test_ascp_level(self):
        for vector in VECTORS['ascp_level']:
            self.check(vector, ascp_level, vector['level'])

    def test_read_port_file(self):
        for vector in VECTORS['read_port_file']:
            with tempfile.TemporaryDirectory() as folder:
                for name, content in vector['files'].items():
                    with open(os.path.join(folder, name), 'w', encoding='utf-8') as port_file:
                        port_file.write(content)
                self.check(vector, read_port_file, folder)

    def test_transfer_spec_from_setup(self):
        for vector in VECTORS['transfer_spec_from_setup']:
            self.check(vector, transfer_spec_from_setup, vector['response'])


if __name__ == '__main__':
    unittest.main()
