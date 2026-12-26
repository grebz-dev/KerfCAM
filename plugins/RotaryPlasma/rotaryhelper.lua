-- Stand-in for the helper of SheetCam's rotary plasma plugin, so that posts which load it still
-- run for flat sheet work. KerfCAM has no rotary height data: sc.QueryDll always returns 0 here.
dllId = 0
qryRAPIDY = 1
qryGETZ = 2
qryCHKEND = 3
qryGETSAFEZ = 4
