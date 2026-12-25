#include "process.h"

#include <cstdlib>
#ifdef UNIX
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace CGE;

Process::Process(){
#ifdef WIN32
  mProcess = INVALID_HANDLE_VALUE;
#endif
}

Process::Process(std::string const& name) : mName(name){
#ifdef WIN32
  mProcess = INVALID_HANDLE_VALUE;
#endif
}

Process::~Process(){
  closeOutput();
#ifdef WIN32
  if (mProcess != INVALID_HANDLE_VALUE)
    CloseHandle(mProcess);
#endif
}

#ifdef WIN32
namespace{

//! an argument quoted as the C runtime takes a command line apart
std::string quoted(const std::string& arg){
  if (!arg.empty() && arg.find_first_of(" \t\"") == std::string::npos)
    return arg;
  std::string ret = "\"";
  size_t backslashes = 0;
  for (char c : arg){
    if (c == '\\'){
      ++backslashes;
      continue;
    }
    //backslashes count twice before a quote only
    ret.append(c == '"' ? backslashes*2+1 : backslashes, '\\');
    backslashes = 0;
    ret += c;
  }
  ret.append(backslashes*2, '\\');
  return ret + "\"";
}

}
#endif

bool Process::start(){
#ifdef WIN32
  //one that ended gives its exit code; one that still runs runs on by itself
  isRunning();
  closeOutput();
  if (mProcess != INVALID_HANDLE_VALUE)
    CloseHandle(mProcess);
  mProcess = INVALID_HANDLE_VALUE;
  mExitCode = -1;

  std::string commandLine = mArguments;
  if (mHasList){
    commandLine = quoted(mName);
    for (const std::string& arg : mArgumentList)
      commandLine += " " + quoted(arg);
  }
  STARTUPINFOEXA startup;
  memset(&startup, 0, sizeof(startup));
  startup.StartupInfo.cb = sizeof(STARTUPINFOA);

  HANDLE writePipe = INVALID_HANDLE_VALUE;
  std::vector<char> attributes;
  DWORD flags = 0;
  if (mCapture){
    SECURITY_ATTRIBUTES inherit = {sizeof(inherit), NULL, TRUE};
    if (!CreatePipe(&mOutput, &writePipe, &inherit, 0)){
      mOutput = INVALID_HANDLE_VALUE;
      return false;
    }
    SetHandleInformation(mOutput, HANDLE_FLAG_INHERIT, 0);
    //the program inherits the pipe alone, not this one's other inheritable handles
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &size);
    attributes.resize(size);
    startup.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)attributes.data();
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size) ||
        !UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &writePipe, sizeof(writePipe), NULL, NULL)){
      CloseHandle(writePipe);
      closeOutput();
      return false;
    }
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdOutput = writePipe;
    startup.StartupInfo.hStdError = writePipe;
    flags = EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW;
  }

  PROCESS_INFORMATION info;
  BOOL ret = CreateProcessA(mName.c_str(), &commandLine[0], NULL, NULL, mCapture, flags, NULL, mWD.empty() ? NULL : mWD.c_str(),
    &startup.StartupInfo, &info);
  if (mCapture){
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    CloseHandle(writePipe);
  }
  if (!ret){
    closeOutput();
    return false;
  }
  mProcess = info.hProcess;
  CloseHandle(info.hThread);
  return true;
#elif defined(UNIX)
  //one that ended gives its exit code; one that still runs runs on by itself
  isRunning();
  closeOutput();
  mExitCode = -1;

  //all made before fork, after which nothing may be allocated
  std::vector<char*> args;
  args.push_back((char*)mName.c_str());
  if (mHasList){
    for (const std::string& arg : mArgumentList)
      args.push_back((char*)arg.c_str());
  }
  else
    args.push_back((char*)mArguments.c_str());
  args.push_back(NULL);
  int output[2] = {-1, -1};
  //closed by exec, or it says why there was none
  int failure[2] = {-1, -1};
  if (mCapture){
    if (pipe(output) != 0)
      return false;
    if (pipe(failure) != 0){
      close(output[0]);
      close(output[1]);
      return false;
    }
    for (int fd : {output[0], output[1], failure[0], failure[1]})
      fcntl(fd, F_SETFD, FD_CLOEXEC);
  }

  pid_t pid = fork();
  if (pid == 0){
    //child
    if (mCapture){
      dup2(output[1], 1);
      dup2(output[1], 2);
    }
    //not in the wrong folder
    if (mWD.empty() || chdir(mWD.c_str()) == 0)
      execvp(mName.c_str(), args.data());
    int err = errno;
    if (mCapture && write(failure[1], &err, sizeof(err)) < 0)
      _exit(126);
    _exit(127); //execvp should not return if successful
  }
  if (mCapture){
    close(output[1]);
    close(failure[1]);
    int err = 0;
    ssize_t got;
    do{
      got = pid > 0 ? read(failure[0], &err, sizeof(err)) : -1;
    } while (got < 0 && pid > 0 && errno == EINTR);
    close(failure[0]);
    if (pid < 0 || got > 0){
      close(output[0]);
      if (pid > 0)
        waitpid(pid, NULL, 0);
      return false;
    }
    mOutput = output[0];
    fcntl(mOutput, F_SETFL, fcntl(mOutput, F_GETFL) | O_NONBLOCK);
  }
  if (pid < 0)
    return false;
  mProcess = pid;
  return true;
#else
  return false;
#endif
}

void Process::closeOutput(){
#ifdef WIN32
  if (mOutput != INVALID_HANDLE_VALUE)
    CloseHandle(mOutput);
  mOutput = INVALID_HANDLE_VALUE;
#elif defined(UNIX)
  if (mOutput >= 0)
    close(mOutput);
  mOutput = -1;
#endif
}

bool Process::readOutput(std::string& output){
  char buffer[4096];
#ifdef WIN32
  while (mOutput != INVALID_HANDLE_VALUE){
    DWORD available = 0;
    //fails once the program is gone and all is read
    if (!PeekNamedPipe(mOutput, NULL, 0, NULL, &available, NULL)){
      closeOutput();
      break;
    }
    if (available == 0)
      return true;
    DWORD got = 0;
    if (!ReadFile(mOutput, buffer, available < sizeof(buffer) ? available : (DWORD)sizeof(buffer), &got, NULL)){
      closeOutput();
      break;
    }
    output.append(buffer, got);
  }
#elif defined(UNIX)
  while (mOutput >= 0){
    ssize_t got = read(mOutput, buffer, sizeof(buffer));
    if (got > 0)
      output.append(buffer, (size_t)got);
    else if (got < 0 && errno == EINTR)
      continue;
    else if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
      return true;
    else
      closeOutput();
  }
#endif
  return false;
}

bool Process::isRunning(){
#ifdef WIN32
  if (mProcess == INVALID_HANDLE_VALUE)
    return false;
  if (WaitForSingleObject(mProcess, 0) == WAIT_TIMEOUT)
    return true;
  DWORD code = 0;
  if (GetExitCodeProcess(mProcess, &code))
    mExitCode = (int)code;
  CloseHandle(mProcess);
  mProcess = INVALID_HANDLE_VALUE;
#elif defined(UNIX)
  if (mProcess <= 0)
    return false;
  int status = 0;
  pid_t ended = waitpid(mProcess, &status, WNOHANG);
  if (ended == 0)
    return true;
  mExitCode = ended == mProcess && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  mProcess = -1;
#endif
  return false;
}

void Process::stop(){
  if (!isRunning())
    return;
#ifdef WIN32
  TerminateProcess(mProcess, (UINT)-1);
  WaitForSingleObject(mProcess, INFINITE);
  isRunning();
#elif defined(UNIX)
  kill(mProcess, SIGKILL);
  waitpid(mProcess, NULL, 0);
  mProcess = -1;
#endif
}
