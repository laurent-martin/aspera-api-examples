#!/usr/bin/env python3
"""
IBM Cloud Object Storage (COS): list the last transfers of a bucket, with the Node API of Aspera Transfer Service.

The parameters come from a file of service credentials (configuration section `coscreds`).
There is no transfer: the files of the command line are not used.
"""

import json
import logging as log

from utils.configuration import Configuration, log_dump
from utils.cos import bucket_node, from_service_credentials

config = Configuration()

with open(config.param('coscreds', 'service_credential_file'), encoding='utf-8') as file:
    credentials = json.load(file)

log.info('Getting node information')
node_api, _ = bucket_node(
    bucket=config.param('coscreds', 'bucket'),
    **from_service_credentials(credentials, config.param('coscreds', 'region')),
)

log.info('Getting transfers')
log_dump('Transfers', node_api.read('ops/transfers'), log.INFO)
