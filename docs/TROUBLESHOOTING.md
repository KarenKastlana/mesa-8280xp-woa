# Which Vulkan driver is running?

[Documentation](README.md) · [Installation](INSTALL.md)

## Check the process and user settings

Open a new PowerShell window from the same launcher you normally use. These commands only read settings.

```powershell
foreach ($name in 'VK_DRIVER_FILES', 'VK_ICD_FILENAMES') {
    [pscustomobject]@{
        Variable = $name
        Process  = [Environment]::GetEnvironmentVariable($name, 'Process')
        User     = [Environment]::GetEnvironmentVariable($name, 'User')
    }
}
```

The process column describes that PowerShell session. An application started earlier can still hold different values. For an installed, globally enabled Turnip setup, expect one path in each field, ending in `Turnip\vulkan\turnip_icd.json`. Empty user values are normal for per-app use.

## Interpret the symptom

| Symptom | What to check |
| --- | --- |
| The selected device says Microsoft Direct3D12 | Launch the viewer through the standard script in the extracted ZIP. Remove any old DZN path from your manual override if you want Turnip alone. |
| ARM64 works but x64 reports no compatible driver | Check the DLL hash against the [December 16 release](EVIDENCE_INDEX.md). The December 15 build could load yet fail to return `vkCreateInstance` to x64 clients. |
| The toolbox says enabled but a game still uses another device | Exit the launcher completely, including its tray process. Check for app-specific launch scripts or a second manifest. |
| No device appears in any client | Check that the manifest and its referenced DLL are together, then confirm that the Qualcomm GPU driver is installed and working. |
| An application fails only in Turbo mode | Switch to standard mode and retest with the same driver and workload. |

## 3DMark Steel Nomad Light

Exit Steam and 3DMark, enable the single Turnip manifest and restart Steam. The tested Demo installation used an x64 front end and an ARM64 rendering process. Inspect the renderer during the workload. Seeing `vulkan-1.dll` identifies the loader only. A loaded `dzn_layer.dll` alone does not establish that DZN rendered the test.

For the recorded run, the renderer loaded `vulkan_freedreno.dll`. The older workaround that also listed `dzn_icd.x64.json` was unnecessary. See the [run details](EVIDENCE_INDEX.md).
