# Git 常用命令笔记

## 配置

```bash
# 设置用户名和邮箱
git config --global user.name "Your Name"
git config --global user.email "your.email@example.com"

# 查看配置
git config --list
git config --global --list

# 设置默认分支名
git config --global init.defaultBranch main

# 设置代理
git config --global http.proxy http://127.0.0.1:7890
git config --global https.proxy http://127.0.0.1:7890

# 取消代理
git config --global --unset http.proxy
git config --global --unset https.proxy
```

## 仓库操作

```bash
# 初始化仓库
git init

# 克隆仓库
git clone <url>
git clone <url> <目录名>

# 克隆指定分支
git clone -b <分支名> <url>
```

## 基本操作

```bash
# 查看状态
git status
git status -s                    # 简洁模式

# 添加文件到暂存区
git add <文件>
git add .                        # 添加所有变更
git add -A                       # 添加所有变更（包括删除）
git add -p                       # 交互式添加（逐个区块确认）

# 提交
git commit -m "提交信息"
git commit -am "提交信息"         # 跳过 git add（仅跟踪过的文件）
git commit --amend               # 修改上一次提交
git commit --amend -m "新信息"    # 修改上一次提交的信息

# 查看提交历史
git log
git log --oneline                # 简洁模式
git log --graph --oneline --all  # 图形化显示所有分支
git log -p                       # 显示详细差异
git log --author="用户名"        # 按作者筛选
git log --since="2024-01-01"     # 按时间筛选
git log -- <文件>                # 查看某文件的提交历史
```

## 远程仓库

```bash
# 查看远程仓库
git remote -v

# 添加远程仓库
git remote add origin <url>

# 删除远程仓库
git remote remove origin

# 推送
git push origin <分支名>
git push -u origin <分支名>       # 设置 upstream
git push --all                   # 推送所有分支
git push --tags                  # 推送所有标签
git push origin --delete <分支名> # 删除远程分支

# 拉取
git pull                         # 拉取并合并
git pull --rebase                # 拉取并变基
git fetch                        # 仅拉取（不合并）
git fetch --all                  # 拉取所有远程
```

## 分支管理

```bash
# 查看分支
git branch                       # 本地分支
git branch -r                    # 远程分支
git branch -a                    # 所有分支

# 创建分支
git branch <分支名>
git checkout -b <分支名>         # 创建并切换

# 切换分支
git checkout <分支名>
git switch <分支名>              # 新式语法

# 删除分支
git branch -d <分支名>           # 已合并的分支
git branch -D <分支名>           # 强制删除（未合并）

# 合并分支
git merge <分支名>               # 合并到当前分支
git merge --no-ff <分支名>       # 禁用快进合并

# 变基
git rebase <分支名>
git rebase -i HEAD~n             # 交互式变基（修改前 n 个提交）
```

## 标签

```bash
# 创建标签
git tag <标签名>
git tag -a <标签名> -m "说明"    # 附注标签

# 查看标签
git tag
git tag -l "v1.*"                # 按模式查找

# 删除标签
git tag -d <标签名>
git push origin --delete <标签名>

# 推送标签
git push origin <标签名>
git push --tags
```

## 撤销与回退

```bash
# 撤销工作区的修改
git restore <文件>               # 丢弃工作区修改
git checkout -- <文件>           # 旧式语法

# 撤销暂存区
git restore --staged <文件>      # 取消暂存
git reset HEAD <文件>            # 旧式语法

# 回退提交
git reset --soft HEAD~1          # 撤销提交，保留工作区和暂存区
git reset --mixed HEAD~1         # 撤销提交和暂存，保留工作区（默认）
git reset --hard HEAD~1          # 完全撤销到上一个版本（⚠️ 危险，会丢失修改）

# 回退到指定提交
git reset --hard <commit-id>

# 撤销某次提交（生成新的反向提交）
git revert <commit-id>
```

## 暂存

```bash
# 暂存当前工作区
git stash
git stash save "说明"            # 带说明的暂存

# 查看暂存列表
git stash list

# 恢复暂存
git stash pop                    # 恢复并删除
git stash apply                  # 恢复但不删除
git stash apply stash@{n}        # 恢复指定暂存

# 删除暂存
git stash drop stash@{n}
git stash clear                  # 清空所有暂存
```

## 差异查看

```bash
# 工作区与暂存区的差异
git diff

# 暂存区与最近提交的差异
git diff --staged
git diff --cached

# 两个分支的差异
git diff <分支1> <分支2>
git diff <分支1>..<分支2>

# 查看某次提交的变更
git show <commit-id>
```

## 子模块

```bash
# 添加子模块
git submodule add <url> <路径>

# 初始化子模块
git submodule init
git submodule update

# 克隆带子模块的仓库
git clone --recursive <url>

# 更新子模块
git submodule update --remote
```

## 其他实用命令

```bash
# 查看文件是谁修改的
git blame <文件>

# 搜索提交信息或代码
git grep "关键词"
git log --grep="关键词"          # 搜索提交信息

# 清理未跟踪的文件
git clean -n                     # 预览要删除的文件
git clean -f                     # 删除未跟踪的文件
git clean -fd                    # 删除未跟踪的文件和目录

# 打包（归档）
git archive -o project.zip HEAD

# 查看命令帮助
git help <命令>
git <命令> --help
```

## 常用工作流程示例

### 日常开发流程

```bash
# 1. 更新到最新代码
git checkout main
git pull

# 2. 创建功能分支
git checkout -b feat/my-feature

# 3. 开发、提交
git add .
git commit -m "feat: 添加新功能"

# 4. 同步远程变更
git fetch origin
git rebase origin/main           # 或 git merge origin/main

# 5. 推送
git push -u origin feat/my-feature

# 6. 合并到主分支（在 GitHub/GitLab 上提 PR，或本地合并）
git checkout main
git merge feat/my-feature
git push

# 7. 删除已完成的分支
git branch -d feat/my-feature
```

### 紧急修复 Bug

```bash
# 暂存当前工作
git stash

# 从主分支创建修复分支
git checkout main
git checkout -b fix/critical-bug

# 修复、提交、推送
git add .
git commit -m "fix: 修复严重问题"
git push -u origin fix/critical-bug

# 切回原分支恢复工作
git checkout <原分支>
git stash pop
```

### 合并多个提交

```bash
git rebase -i HEAD~3             # 合并最近 3 个提交
# 在编辑器中，将 pick 改为 squash 或 s，保存退出
# 然后编辑合并后的提交信息
```

## 提交信息规范（Conventional Commits）

```
<type>(<scope>): <subject>

<body>
```

| Type       | 说明                     |
| ---------- | ------------------------ |
| `feat`     | 新功能                   |
| `fix`      | Bug 修复                 |
| `docs`     | 文档变更                 |
| `style`    | 代码格式（不影响功能）   |
| `refactor` | 重构                     |
| `perf`     | 性能优化                 |
| `test`     | 测试相关                 |
| `chore`    | 构建/工具/依赖相关       |
| `ci`       | CI 配置变更              |

---

> **提示**: 使用 `git <命令> --help` 查看每个命令的详细文档。
