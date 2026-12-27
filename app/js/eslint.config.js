import js from '@eslint/js';
import globals from 'globals';

export default [
    js.configs.recommended,
    {
        languageOptions: { globals: globals.node },
        rules: {
            // properties: names of the API parameters are in snake case
            camelcase: ['error', { properties: 'never' }],
            eqeqeq: 'error',
            'no-var': 'error',
            'object-shorthand': 'error',
            'prefer-const': 'error',
            'prefer-template': 'error',
        },
    },
];
