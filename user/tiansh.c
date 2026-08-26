// Tian's Shell for xv6
// Portable version with compatibility layer for xv6's limited libc

#include "kernel/types.h"
#include "user/user.h"
#include "kernel/fcntl.h"

// Compatibility definitions
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

#define STDIN_FILENO  0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

#define bool int
#define true  1
#define false 0

// Compatibility functions (prefixed to avoid GCC builtin conflicts)
char*
xstrdup(const char *s)
{
  int len = strlen(s);
  char *p = malloc(len + 1);
  if(p)
    memcpy(p, s, len + 1);
  return p;
}

char*
xstrncpy(char *dst, const char *src, int n)
{
  int i;
  for(i = 0; i < n && src[i]; i++)
    dst[i] = src[i];
  for( ; i < n; i++)
    dst[i] = '\0';
  return dst;
}

int
xstrcspn(const char *s, const char *reject)
{
  int n = 0;
  while(*s){
    if(strchr(reject, *s))
      return n;
    s++;
    n++;
  }
  return n;
}

void*
xrealloc(void *old, uint oldsize, uint newsize)
{
  void *new;
  if(newsize <= oldsize)
    return old;
  new = malloc(newsize);
  if(new == 0)
    return 0;
  memcpy(new, old, oldsize);
  free(old);
  return new;
}

int
xdup2(int oldfd, int newfd)
{
  if(oldfd == newfd)
    return newfd;
  close(newfd);
  return dup(oldfd);
}

// Shell constants
#define MAX_HISTORY  100
#define TOK_BUFSIZE  64
#define ALIAS_COUNT  100
#define PATH_MAX     256

char *history_cmd[MAX_HISTORY] = {0};
int   history_count = 0;

typedef struct {
  char *key;
  char *value;
} Alias;

Alias aliases[ALIAS_COUNT];
int   alias_count = 0;

// Forward declarations
void   add_alias(char *key, char *value);
void   remove_alias(char *key);
char*  sh_read_line(void);
char** sh_split_line(char *line);
void   free_tokens(char **tokens);
int    sh_launch(char **args);
int    sh_execute(char **args);
int    sh_execute_pipe(char **args);
char** expand_alias_tokens(char **args);
char*  sh_history_expand(char *line);
char*  preprocess_pipe(char *line);
int    sh_cd(char **args);
int    sh_exit(char **args);
int    sh_history(char **args);
int    sh_alias(char **args);
int    sh_help(char **args);

char *builtin_str[] = {
  "cd", "exit", "history", "alias", "help", 0
};

int (*builtin_func[])(char **) = {
  &sh_cd, &sh_exit, &sh_history, &sh_alias, &sh_help
};

int
sh_num_builtins(void)
{
  return sizeof(builtin_str) / sizeof(char*) - 1;
}

// PATH search — xv6 has no env vars, hardcode standard paths
static char *path_dirs[] = { "/", 0 };

int
execvp(const char *file, char **argv)
{
  char fullpath[PATH_MAX];

  if(strchr(file, '/'))
    return exec(file, argv);

  for(int i = 0; path_dirs[i]; i++){
    char *dir = path_dirs[i];
    int dlen = strlen(dir);
    int flen = strlen(file);

    if(dlen + 1 + flen >= PATH_MAX)
      continue;

    strcpy(fullpath, dir);
    if(dir[dlen - 1] != '/'){
      fullpath[dlen] = '/';
      dlen++;
    }
    strcpy(fullpath + dlen, file);
    exec(fullpath, argv);
  }

  return exec(file, argv);
}

// Alias management
void
add_alias(char *key, char *value)
{
  remove_alias(key);
  if(alias_count < ALIAS_COUNT){
    aliases[alias_count].key   = xstrdup(key);
    aliases[alias_count].value = xstrdup(value);
    alias_count++;
  }
}

void
remove_alias(char *key)
{
  for(int i = 0; i < alias_count; i++){
    if(strcmp(aliases[i].key, key) == 0){
      free(aliases[i].key);
      free(aliases[i].value);
      for(int j = i; j < alias_count - 1; j++)
        aliases[j] = aliases[j + 1];
      alias_count--;
      return;
    }
  }
}

// Pipe preprocessing — add spaces around |
char*
preprocess_pipe(char *line)
{
  int count = 0;
  for(int i = 0; line[i]; i++)
    if(strchr("|();", line[i])) count++;

  if(count == 0)
    return xstrdup(line);

  char *newline = malloc(strlen(line) + count * 2 + 1);
  int pos = 0;
  for(int i = 0; line[i]; i++){
    if(strchr("|();", line[i])){
      newline[pos++] = ' ';
      newline[pos++] = line[i];
      newline[pos++] = ' ';
    } else {
      newline[pos++] = line[i];
    }
  }
  newline[pos] = '\0';
  return newline;
}

// History expansion — !N and !!
char*
sh_history_expand(char *line)
{
  int len = strlen(line);
  if(len > 0 && line[len - 1] == '\n')
    line[len - 1] = '\0';

  // !N
  if(line[0] == '!'){
    if(line[1] >= '0' && line[1] <= '9'){
      int num = atoi(line + 1);
      if(num < 1 || num > history_count){
        fprintf(2, "sh: !%d: event not found\n", num);
        return xstrdup("");
      }
      return xstrdup(history_cmd[num - 1]);
    }
  }

  // !!
  char *bang = 0;
  for(int i = 0; line[i]; i++){
    if(line[i] == '!' && line[i+1] == '!'){
      bang = line + i;
      break;
    }
  }
  if(bang){
    if(history_count == 0){
      fprintf(2, "sh: no history\n");
      return xstrdup("");
    }
    char *last = xstrdup(history_cmd[history_count - 1]);
    int llen = strlen(last);
    if(llen > 0 && last[llen - 1] == '\n')
      last[llen - 1] = '\0';

    int prefix_len = bang - line;
    int suffix_len = strlen(bang + 2);

    char *result = malloc(prefix_len + strlen(last) + suffix_len + 1);
    xstrncpy(result, line, prefix_len);
    strcpy(result + prefix_len, last);
    strcpy(result + prefix_len + strlen(last), bang + 2);
    free(last);
    return result;
  }

  // Save to history (skip duplicates and empty lines)
  if(line[0] && history_count > 0
     && strcmp(history_cmd[history_count - 1], line) == 0)
    return xstrdup(line);

  if(line[0] && history_count < MAX_HISTORY){
    history_cmd[history_count] = xstrdup(line);
    history_count++;
  }
  return xstrdup(line);
}

// ─── Terminal line editor ───────────────────────────────────────────────────

#define PROMPT "trunk@trick$ "
#define PROMPT_LEN 14

// Check if buf starts with ESC sequence; returns history offset or 0.
// ESC[A = up arrow (returns 1), ESC[B = down arrow (returns 2)
static int
is_arrow(char *buf, int len)
{
  if(len >= 3 && buf[0] == 27 && buf[1] == '[' && buf[2] == 'A') return 1;
  if(len >= 3 && buf[0] == 27 && buf[1] == '[' && buf[2] == 'B') return 2;
  return 0;
}

// xv6 console is line-buffered: kernel echoes during typing and handles
// backspace/Ctrl-U. We just read the finished line and detect ESC sequences.
char*
sh_read_line(void)
{
  static char buf[512];
  char* his = PROMPT;
  his += strlen(PROMPT);
  int len;
  int arrow;

  write(1, PROMPT, PROMPT_LEN);
  memset(buf, 0, sizeof(buf));
  gets(buf, sizeof(buf));

  // EOF
  len = strlen(buf);
  if(len == 0)
    return 0;

  // Strip trailing newline (gets() may include it)
  if(buf[len-1] == '\n'){
    buf[len-1] = '\0';
    len--;
  }

  // Detect arrow keys mixed into input (kernel echoes them but they end up here)
  arrow = is_arrow(buf, len);

  if(arrow == 1){  // UP — recall previous history entry
    // Save the text after the ESC seq as search prefix (optional: filter history)
    char *rest = buf + 3;

    if(history_count == 0)
      return xstrdup("");

    // If rest is non-empty, search history for matching prefix
    if(rest[0]){
      int plen = strlen(rest);
      for(int i = history_count - 1; i >= 0; i--){
        if(memcmp(history_cmd[i], rest, plen) == 0)
          return xstrdup(history_cmd[i]);
      }
    }
    // Just return the last command
    return xstrdup(history_cmd[history_count - 1]);
  }

  if(arrow == 2){  // DOWN — not very useful without state, ignore
    return xstrdup("");
  }

  return xstrdup(buf);
}

// Quote-aware tokenizer
char**
sh_split_line(char *line)
{
  int bufsize = TOK_BUFSIZE;
  int pos = 0;
  char **tokens = malloc(bufsize * sizeof(char*));
  if(!tokens){
    fprintf(2, "sh: allocation error\n");
    exit(EXIT_FAILURE);
  }

  char *p = line;
  char *token_start = 0;
  int   token_len = 0;
  char  quote_char = 0;

  while(*p){
    if(quote_char){
      if(*p == quote_char){
        tokens[pos] = malloc(token_len + 1);
        xstrncpy(tokens[pos], token_start, token_len);
        tokens[pos][token_len] = '\0';
        pos++;

        if(pos >= bufsize){
          int oldsize = bufsize * sizeof(char*);
          bufsize += TOK_BUFSIZE;
          tokens = xrealloc(tokens, oldsize, bufsize * sizeof(char*));
          if(!tokens){
            fprintf(2, "sh: allocation error\n");
            exit(EXIT_FAILURE);
          }
        }
        quote_char = 0;
        token_start = 0;
        token_len = 0;
        p++;
      } else {
        token_len++;
        p++;
      }
    } else {
      if(*p == '\'' || *p == '"'){
        if(token_start){
          tokens[pos] = malloc(token_len + 1);
          xstrncpy(tokens[pos], token_start, token_len);
          tokens[pos][token_len] = '\0';
          pos++;
          if(pos >= bufsize){
            int oldsize = bufsize * sizeof(char*);
            bufsize += TOK_BUFSIZE;
            tokens = xrealloc(tokens, oldsize, bufsize * sizeof(char*));
            if(!tokens){
              fprintf(2, "sh: allocation error\n");
              exit(EXIT_FAILURE);
            }
          }
        }
        quote_char = *p;
        token_start = p + 1;
        token_len = 0;
        p++;
      } else if(strchr(" \t\r\n\a", *p)){
        if(token_start){
          tokens[pos] = malloc(token_len + 1);
          xstrncpy(tokens[pos], token_start, token_len);
          tokens[pos][token_len] = '\0';
          pos++;
          if(pos >= bufsize){
            int oldsize = bufsize * sizeof(char*);
            bufsize += TOK_BUFSIZE;
            tokens = xrealloc(tokens, oldsize, bufsize * sizeof(char*));
            if(!tokens){
              fprintf(2, "sh: allocation error\n");
              exit(EXIT_FAILURE);
            }
          }
          token_start = 0;
          token_len = 0;
        }
        p++;
      } else {
        if(!token_start)
          token_start = p;
        token_len++;
        p++;
      }
    }
  }

  if(token_start){
    tokens[pos] = malloc(token_len + 1);
    xstrncpy(tokens[pos], token_start, token_len);
    tokens[pos][token_len] = '\0';
    pos++;
  }

  tokens[pos] = 0;
  return tokens;
}

void
free_tokens(char **tokens)
{
  for(int i = 0; tokens[i]; i++)
    free(tokens[i]);
  free(tokens);
}

// Alias expansion
char**
expand_alias_tokens(char **args)
{
  char *expansion = 0;
  for(int i = 0; i < alias_count; i++){
    if(strcmp(aliases[i].key, args[0]) == 0){
      expansion = aliases[i].value;
      break;
    }
  }
  if(!expansion)
    return args;

  int exp_len = strlen(expansion);
  char *exp_dup = malloc(exp_len + 1);
  strcpy(exp_dup, expansion);

  char **exp_tokens = sh_split_line(exp_dup);
  free(exp_dup);

  int exp_count = 0;
  while(exp_tokens[exp_count]) exp_count++;
  int rest_count = 0;
  for(int i = 1; args[i]; i++) rest_count++;

  char **result = malloc((exp_count + rest_count + 1) * sizeof(char*));
  int idx = 0;
  for(int i = 0; i < exp_count; i++)
    result[idx++] = exp_tokens[i];
  free(exp_tokens);
  for(int i = 1; args[i]; i++)
    result[idx++] = args[i];
  result[idx] = 0;

  return result;
}

// Setup redirections in args and return. Handles <, >, >>.
// Called in child process before exec; on error, prints and exits.
static void
setup_redir(char **args)
{
  for(int i = 0; args[i]; i++){
    if(strcmp(args[i], "<") == 0 && args[i+1]){
      close(0);
      if(open(args[i+1], O_RDONLY) < 0){
        fprintf(2, "sh: cannot open %s\n", args[i+1]);
        exit(EXIT_FAILURE);
      }
      args[i] = 0;      // cut args here
      return;
    }
    if(strcmp(args[i], ">") == 0 && args[i+1]){
      close(1);
      if(open(args[i+1], O_WRONLY|O_CREATE|O_TRUNC) < 0){
        fprintf(2, "sh: cannot create %s\n", args[i+1]);
        exit(EXIT_FAILURE);
      }
      args[i] = 0;
      return;
    }
    if(strcmp(args[i], ">>") == 0 && args[i+1]){
      close(1);
      // xv6 has no lseek, so >> is same as > for now
      if(open(args[i+1], O_WRONLY|O_CREATE) < 0){
        fprintf(2, "sh: cannot create %s\n", args[i+1]);
        exit(EXIT_FAILURE);
      }
      args[i] = 0;
      return;
    }
  }
}

// Launch external command
int
sh_launch(char **args)
{
  int pid = fork();
  if(pid == 0){
    setup_redir(args);
    if(execvp(args[0], args) == -1){
      fprintf(2, "sh: %s: command not found\n", args[0]);
      exit(EXIT_FAILURE);
    }
  } else if(pid < 0){
    fprintf(2, "sh: fork failed\n");
  } else {
    wait(0);
  }
  return 1;
}

// Execute commands inside ( ... ) — each command forks, they share stdout.
// args[0] == "("; matching ")" is found, commands split by ";".
static void
sh_run_subshell(char **args)
{
  int depth = 1, end = 1, i, j, argc, pid;
  char *cmd_argv[32];

  while(args[end] && depth > 0){
    if(strcmp(args[end], "(") == 0) depth++;
    else if(strcmp(args[end], ")") == 0) depth--;
    end++;
  }

  i = 1;  // skip "("
  while(i < end - 1){
    int cmd_start = i;
    while(i < end - 1 && strcmp(args[i], ";") != 0)
      i++;
    argc = i - cmd_start;
    if(argc == 0){ i++; continue; }

    for(j = 0; j < argc && j < 31; j++)
      cmd_argv[j] = args[cmd_start + j];
    cmd_argv[argc] = 0;

    pid = fork();
    if(pid == 0){
      setup_redir(cmd_argv);
      for(j = 0; j < sh_num_builtins(); j++){
        if(strcmp(builtin_str[j], cmd_argv[0]) == 0)
          exit((*builtin_func[j])(cmd_argv));
      }
      if(execvp(cmd_argv[0], cmd_argv) < 0){
        fprintf(2, "sh: %s: command not found\n", cmd_argv[0]);
        exit(EXIT_FAILURE);
      }
    } else {
      wait(0);
    }
    i++;  // skip ";"
  }
  exit(EXIT_SUCCESS);
}

// Pipe execution
int
sh_execute_pipe(char **args)
{
  int num_cmds = 1;
  int depth = 0;
  for(int i = 0; args[i]; i++){
    if(strcmp(args[i], "(") == 0) depth++;
    else if(strcmp(args[i], ")") == 0) depth--;
    else if(depth == 0 && strcmp(args[i], "|") == 0)
      num_cmds++;
  }

  char **cmd_starts[16];
  int    cmd_index = 0;
  int    needs_free[16];

  for(int i = 0; i < 16; i++) needs_free[i] = 0;

  depth = 0;
  cmd_starts[cmd_index] = args;
  for(int i = 0; args[i]; i++){
    if(strcmp(args[i], "(") == 0) depth++;
    else if(strcmp(args[i], ")") == 0) depth--;
    else if(depth == 0 && strcmp(args[i], "|") == 0){
      args[i] = 0;
      cmd_starts[++cmd_index] = &args[i + 1];
    }
  }

  for(int i = 0; i <= cmd_index; i++){
    if(strcmp(cmd_starts[i][0], "(") == 0) continue;  // subshell, skip alias
    for(int j = 0; j < alias_count; j++){
      if(strcmp(cmd_starts[i][0], aliases[j].key) == 0){
        cmd_starts[i] = expand_alias_tokens(cmd_starts[i]);
        needs_free[i] = 1;
      }
    }
  }

  int pipes[15][2];
  for(int i = 0; i < num_cmds - 1; i++){
    if(pipe(pipes[i]) < 0){
      fprintf(2, "sh: pipe failed\n");
      return 1;
    }
  }

  for(int i = 0; i < num_cmds; i++){
    int pid = fork();
    if(pid == 0){
      if(i > 0)
        xdup2(pipes[i - 1][0], STDIN_FILENO);
      if(i < num_cmds - 1)
        xdup2(pipes[i][1], STDOUT_FILENO);

      for(int j = 0; j < num_cmds - 1; j++){
        close(pipes[j][0]);
        close(pipes[j][1]);
      }

      // Subshell segment?
      if(strcmp(cmd_starts[i][0], "(") == 0){
        sh_run_subshell(cmd_starts[i]);
      }

      setup_redir(cmd_starts[i]);

      for(int j = 0; j < sh_num_builtins(); j++){
        if(strcmp(builtin_str[j], cmd_starts[i][0]) == 0)
          exit((*builtin_func[j])(cmd_starts[i]));
      }

      if(execvp(cmd_starts[i][0], cmd_starts[i]) < 0){
        fprintf(2, "sh: %s: command not found\n", cmd_starts[i][0]);
        exit(EXIT_FAILURE);
      }
    }
  }

  for(int i = 0; i < num_cmds - 1; i++){
    close(pipes[i][0]);
    close(pipes[i][1]);
  }

  for(int i = 0; i < num_cmds; i++)
    wait(0);

  for(int i = 0; i < 16; i++)
    if(needs_free[i])
      free(cmd_starts[i]);

  return 1;
}

// Builtin commands
int
sh_cd(char **args)
{
  if(args[1] == 0){
    fprintf(2, "sh: cd: expected argument\n");
  } else if(chdir(args[1]) < 0){
    fprintf(2, "sh: cd: %s: failed\n", args[1]);
  }
  return 1;
}

int
sh_exit(char **args)
{
  for(int i = 0; i < history_count; i++){
    free(history_cmd[i]);
    history_cmd[i] = 0;
  }
  return 0;
}

int
sh_history(char **args)
{
  for(int i = 0; i < history_count; i++)
    printf("%d  %s\n", i + 1, history_cmd[i]);
  return 1;
}

int
sh_alias(char **args)
{
  if(args[1] == 0){
    for(int i = 0; i < alias_count; i++)
      printf("alias %s='%s'\n", aliases[i].key, aliases[i].value);
    return 1;
  }
  char *eq = strchr(args[1], '=');
  if(eq){
    *eq = '\0';
    add_alias(args[1], eq + 1);
  }
  return 1;
}

int
sh_help(char **args)
{
  printf("Tian's Shell for xv6\n");
  printf("Builtins: cd, exit, history, alias, help\n");
  printf("Features: pipes (|), quotes, history (!N, !!), aliases\n");
  return 1;
}

// Main execution dispatcher
int
sh_execute(char **args)
{
  if(args[0] == 0)
    return 1;

  // Subshell without pipe: (cmd1 ; cmd2)
  if(strcmp(args[0], "(") == 0){
    int pid = fork();
    if(pid == 0){
      sh_run_subshell(args);
    } else {
      wait(0);
    }
    return 1;
  }

  for(int i = 0; args[i]; i++){
    if(strcmp(args[i], "|") == 0)
      return sh_execute_pipe(args);
  }

  char **expanded = expand_alias_tokens(args);
  int needs_free = (expanded != args);

  for(int i = 0; i < sh_num_builtins(); i++){
    if(strcmp(expanded[0], builtin_str[i]) == 0){
      int r = (*builtin_func[i])(expanded);
      if(needs_free) free(expanded);
      return r;
    }
  }

  int r = sh_launch(expanded);
  if(needs_free) free(expanded);
  return r;
}

// Main loop
void
sh_loop(void)
{
  char *line;
  char *expanded;
  char *processed;
  char **args;
  int   status;

  do {
    line = sh_read_line();
    if(line == 0){
      printf("\n");
      break;
    }

    expanded  = sh_history_expand(line);
    processed = preprocess_pipe(expanded);
    args      = sh_split_line(processed);

    status = sh_execute(args);

    free(line);
    free(expanded);
    free(processed);
    free_tokens(args);
  } while(status);
}

int
main(void)
{
  int fd;

  while((fd = open("console", O_RDWR)) >= 0){
    if(fd >= 3){
      close(fd);
      break;
    }
  }

  printf("Tian's Shell for xv6 — type 'help' for builtins\n");
  sh_loop();
  exit(0);
}
