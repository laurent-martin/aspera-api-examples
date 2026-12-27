#!/usr/bin/env python3
"""
IBM Cloud Object Storage (COS): list the last transfers of a bucket, with the Node API of Aspera Transfer Service.

The parameters come from service credentials of IBM Cloud, in the section `cos_service` of the configuration file.
There is no transfer: the files of the command line are not used.
"""

import logging as log

from utils.configuration import Configuration, log_dump
from utils.cos import bucket_node, from_service_credentials

config = Configuration()

log.info('Getting node information')
node_api, _ = bucket_node(
    bucket=config.param('cos_service', 'bucket'),
    identity=config.param('cos', 'identity'),
    **from_service_credentials(
        config.param('cos_service', 'service_credentials'), config.param('cos_service', 'region')
    ),
)

log.info('Getting transfers')
log_dump('Transfers', node_api.read('ops/transfers'), log.INFO)
