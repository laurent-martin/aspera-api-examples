"""Access to the Node API of IBM Cloud Object Storage (COS): Aspera Transfer Service."""

import json
import xml.dom.minidom

from utils.configuration import basic_authorization
from utils.rest import MIME_FORM, MIME_JSON, Rest, send

GRANT_TYPE_API_KEY = 'urn:ibm:params:oauth:grant-type:apikey'


def bucket_node(*, endpoint, bucket, key, crn, identity):
    """
    Get access to the Node API of Aspera Transfer Service for a bucket.

    :param endpoint: storage endpoint: `https://...`
    :param bucket: name of the bucket
    :param key: API key
    :param crn: resource instance id
    :param identity: URL of the authentication service of IBM Cloud
    :return: REST client of the Node API, and storage credentials for the transfer spec
    """
    # connection information of Aspera for the bucket, with the S3 API
    token = iam_token(identity, key, {'response_type': 'cloud_iam'})
    response = send(
        'GET',
        f'{endpoint}/{bucket}',
        headers={
            'Accept': 'application/xml',
            'Authorization': f'{token["token_type"]} {token["access_token"]}',
            'ibm-service-instance-id': crn,
        },
        params={'faspConnectionInfo': True},
    )
    info = xml.dom.minidom.parseString(response.content)

    # delegated token, for the Node API to access the storage
    storage_credentials = {
        'type': 'token',
        'token': iam_token(
            identity, key, {'response_type': 'delegated_refresh_token', 'receiver_client_ids': 'aspera_ats'}
        ),
    }
    access_key = info.getElementsByTagName('AccessKey')[0]
    node_api = Rest(xml_text(info, 'ATSEndpoint'))
    node_api.add_headers(
        {
            'Authorization': basic_authorization(xml_text(access_key, 'Id'), xml_text(access_key, 'Secret')),
            'X-Aspera-Storage-Credentials': json.dumps(storage_credentials),
        }
    )
    return node_api, storage_credentials


def from_service_credentials(credentials, region):
    """
    Get the parameters of `bucket_node` from service credentials.

    :param credentials: service credentials, from JSON
    :param region: region of the bucket
    :return: parameters: `endpoint`, `key`, `crn`
    """
    missing_keys = [key for key in ('apikey', 'endpoints', 'resource_instance_id') if key not in credentials]
    if missing_keys:
        raise ValueError(f'Missing keys in service credentials: {", ".join(missing_keys)}')
    endpoints = send('GET', credentials['endpoints'], headers={'Accept': MIME_JSON}).json()
    return {
        'endpoint': f'https://{endpoints["service-endpoints"]["regional"][region]["public"][region]}',
        'key': credentials['apikey'],
        'crn': credentials['resource_instance_id'],
    }


def iam_token(identity, key, parameters):
    """
    Generate a token of IBM Cloud with an API key.

    :param identity: URL of the authentication service of IBM Cloud
    :param key: API key
    :param parameters: additional parameters of the request
    :return: response data
    """
    return send(
        'POST',
        f'{identity}/token',
        headers={'Accept': MIME_JSON, 'Content-Type': MIME_FORM},
        data={'grant_type': GRANT_TYPE_API_KEY, 'apikey': key, **parameters},
    ).json()


def xml_text(element, name):
    """
    Get the text of the first XML element with a name.

    :param element: XML element to search
    :param name: name of the element to find
    :return: text of the element
    """
    return element.getElementsByTagName(name)[0].firstChild.nodeValue
