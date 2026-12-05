# exec-redirect

运行时的脚本 shebang 重定向库，做法与 termux-exec 相同：不修改任何文件，而是通过
`LD_PRELOAD` 在进程执行脚本时，把 shebang 里的解释器路径映射到安装前缀。

```
#!/bin/sh            ->  #!/opt/app/bin/sh
#!/usr/bin/python3   ->  #!/opt/app/bin/python3
#!/usr/bin/env python3 -> #!/opt/app/bin/env python3
```

脚本本身一个字节都不改，`$0` 仍是原始路径，去掉 `LD_PRELOAD` 即完全恢复原状。

## 构建

前缀在构建期确定并编译进库，未指定时为 `/usr/local`：

```sh
autoreconf -i
./configure --prefix=/opt/app
make
make check
sudo make install
```

`--prefix` 必须是绝对路径，且必须是**目标机上的运行时路径**；打包时的 `DESTDIR`
不会被带进库中。prefix 在运行期不可修改，这是刻意的设计——该库会被注入到前缀环境
里的所有进程，行为必须完全可预测。

## 启用

```sh
. /opt/app/share/exec-redirect/exec-redirect.sh
```

或直接 `LD_PRELOAD=/opt/app/lib/libexec_redirect.so`。子进程会继承 `LD_PRELOAD`，
因此整棵进程树都会生效。

## 映射规则

| shebang 中的解释器 | 映射为 |
| --- | --- |
| `/bin/*` | `$PREFIX/bin/*` |
| `/usr/bin/*` | `$PREFIX/bin/*` |
| `/usr/local/bin/*` | `$PREFIX/bin/*` |
| `/sbin/*`、`/usr/sbin/*` | `$PREFIX/bin/*` |
| `/usr/bin/env` | `$PREFIX/bin/env`（其后的参数原样保留） |

只有映射后的解释器确实存在于前缀中且可执行时才重定向，否则原样转发，由内核报告真实
错误，不会出现"库自己编造的错误信息"。

## 拦截点

`execve`、`execv`、`execvp`、`execvpe`、`execl`、`execlp`、`execle`、`fexecve`、
`posix_spawn`、`posix_spawnp`。

glibc 的 `execv*`/`execl*` 内部直接调用 `__execve`，`posix_spawn` 也不经过可拦截的
`execve`，所以这些入口都必须单独 hook；只拦 `execve` 会导致大量进程静默失效。

## 已实现的行为约束

- **argv 复刻**：按内核语义拼出 `[解释器, (可选参数)?, 脚本路径, argv[1:]...]`；
  可选参数作为**一个**参数传递，不拆分（`env -S` 由 `env` 自行拆分）。
- **权限语义**：重定向前校验脚本的可执行位，避免把不可执行的脚本变成可执行。
- **幂等**：shebang 已指向前缀时不做任何处理。
- **防环**：`_EXEC_REDIRECT_DEPTH` 计数，同一进程树最多连续重定向 4 次。
- **安全进程**：`AT_SECURE`（setuid/setgid）为真时完全放行。

## 已知边界

- **静态链接程序**：不经过 libc 动态符号表，`LD_PRELOAD` 无效，其 exec 的脚本不会被
  重定向。
- **setuid/setgid 程序**：按设计不生效。
- **`system()` / `popen()`**：内部硬编码的 `/bin/sh` 不在拦截范围内。前缀环境中若
  `/bin/sh` 不存在，这类调用会失败，这是本库职责边界之外的取舍。
- **`execveat()`**：未拦截。
- shebang 超长（内核 127/256 字节上限）的脚本在我们这里反而能运行，属行为差异。

## 调试

- `_EXEC_REDIRECT_DISABLE=1`：关闭重定向。
- `_EXEC_REDIRECT_DEPTH`：内部递归计数，不要手工设置。

## 测试

`make check` 包含单元测试（shebang 解析与映射）和集成测试（真实 exec 一个夹具脚本
树）。测试使用构建目录下的独立前缀，不需要对安装前缀有写权限。
