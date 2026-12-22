$listener = [System.Net.HttpListener]::new()
$listener.Prefixes.Add("http://localhost:8000/")
$listener.Start()
Write-Host "Ready! Open http://localhost:8000/sim/index.html (leave this window open)"
$mime = @{ ".html"="text/html"; ".js"="application/javascript"; ".css"="text/css"; ".wasm"="application/wasm"; ".png"="image/png"; ".svg"="image/svg+xml"; ".json"="application/json" }
try {
  while ($listener.IsListening) {
    $ctx = $listener.GetContext()
    $rel = $ctx.Request.Url.AbsolutePath.TrimStart('/')
    if (-not $rel) { $rel = "index.html" }
    $path = Join-Path (Get-Location) $rel
    if (Test-Path $path -PathType Leaf) {
      $ext = [System.IO.Path]::GetExtension($path).ToLower()
      $ctx.Response.ContentType = if ($mime[$ext]) { $mime[$ext] } else { "application/octet-stream" }
      $ctx.Response.AddHeader("Cache-Control", "no-store")
      $ctx.Response.AddHeader("Cross-Origin-Opener-Policy", "same-origin")
      $ctx.Response.AddHeader("Cross-Origin-Embedder-Policy", "require-corp")
      $bytes = [System.IO.File]::ReadAllBytes($path)
      $ctx.Response.ContentLength64 = $bytes.Length
      $ctx.Response.OutputStream.Write($bytes, 0, $bytes.Length)
    } else {
      $ctx.Response.StatusCode = 404
    }
    $ctx.Response.Close()
  }
} finally { $listener.Stop() }
