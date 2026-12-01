# Materials data resources

`zotero-schema.json` is the Zotero data-model schema used as ATHENA's
authoritative list of bibliographic item types, fields, creator roles, CSL
mappings, and localized labels.

- Source: https://github.com/zotero/zotero-schema
- Pinned commit: `b86c79b56479cadac3288e1f122cf34ef04e8809`
- Schema version: `45`
- SHA-256: `80014a0bf4aec5f2a82b5b70372d9b820a6d2deae4af9fc403d6aac7fbb8d42f`

The schema is data served publicly by the Zotero API. Update it deliberately;
do not replace it with an unpinned network download at runtime.

ATHENA's book schema uses a separate `subtitle` field in place of Zotero's
`abstractNote`. Other item types retain their upstream field definitions.
