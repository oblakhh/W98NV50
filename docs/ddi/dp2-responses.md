# DrawPrimitives2 responses (DX9 queries)

Answers open question 10 as far as documentation goes (2026-10-30).
**From documentation only; not observed on Windows 98**: nv50hal.dll is a
DX8-level driver, announces no query types, and no query token has
arrived (runtime.md §6).

Sources: Microsoft's DDI reference pages for `D3DHAL_DP2RESPONSE`,
`D3DHAL_DP2RESPONSEQUERY` and `D3DHAL_DP2ISSUEQUERY`
(github.com/MicrosoftDocs/windows-driver-docs-ddi, `wdk-ddi-src/content/d3dhal/`,
commit 7515063), the Windows SDK `um/d3dhal.h` text (github.com/tpn/winsdk-10
@ 9b69fd26, reference only) and windows-rs 0.58.0, which agree on the
layouts declared in `hal32/ddi/d3dhal9x.h`.

## Protocol

1. The runtime creates a query with `D3DDP2OP_CREATEQUERY`
   (`dwQueryID`, `D3DQUERYTYPE`) and destroys it with `D3DDP2OP_DELETEQUERY`.
2. `D3DDP2OP_ISSUEQUERY` carries `wPrimitiveCount` `D3DHAL_DP2ISSUEQUERY`
   records (`dwQueryID`, `dwFlags`). `D3DISSUE_BEGIN` starts the query (the
   runtime does not ask for data in that state); `D3DISSUE_END` moves it to
   "issued", results become available when it is signalled. Records with
   `dwFlags == 0` may be ignored.
3. When queries issued earlier have completed, the driver answers in the
   same DrawPrimitives2 call: it **overwrites the incoming command buffer**
   with a response buffer, puts the **size of the response buffer in
   `dwErrorOffset`** and returns `ddrval = D3D_OK`.
4. The response buffer is a sequence of `D3DHAL_DP2RESPONSE` headers
   (8 bytes: `bCommand`, `bReserved`, `wStateCount`, `dwTotalSize`):
   - `bCommand = D3DDP2OP_RESPONSEQUERY` (88): `wStateCount` responses
     follow, each a `D3DHAL_DP2RESPONSEQUERY` (`dwQueryID`, `dwSize`)
     followed by `dwSize` bytes of result;
   - `bCommand = D3DDP2OP_RESPONSECONTINUE` (87): `wStateCount` should be 0
     and is ignored by the runtime;
   - `dwTotalSize` is the size of the header plus everything that belongs
     to it, so the runtime can skip it.
   Both response tokens "can come only from the driver" (SDK comment).
5. Result data per query type: a `BOOL` (always `TRUE`) for
   `D3DQUERYTYPE_EVENT`, sent only once the GPU has finished everything
   before the event's END; a `DWORD` pixel count for
   `D3DQUERYTYPE_OCCLUSION` (multisample counts converted to pixels,
   rounding up); `D3DDEVINFO_VCACHE` for `D3DQUERYTYPE_VCACHE`.

The query types a driver supports are announced through GetDriverInfo2
`D3DGDI2_TYPE_GETD3DQUERYCOUNT` / `GETD3DQUERY` (`DD_GETD3DQUERY*DATA`).

## Still open (VM)

These matter only for a DX9-level driver (DX9 queries).

- What `D3DDP2OP_RESPONSECONTINUE` asks the runtime to do (the pages only
  say how to fill it); presumably "more responses pending".
- How the 9x runtime polls `GetData`: does it send a DrawPrimitives2 with an
  empty command buffer (or only ISSUEQUERY records) to collect responses, and
  how large the command buffer is guaranteed to be for the overwrite.
- Whether the 9x DX9.0c runtime uses the same path at all (the pages
  describe the DDI generally, without naming Windows 9x).

