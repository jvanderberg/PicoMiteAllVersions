/*
 * drivers/fs_hal_stat/fs_hal_stat_helpers.c
 *
 * Drive-aware file existence / file size helpers for ports whose files are
 * reached through hal_fs_stat (the host ports and pc386). Ports with a
 * littlefs A: drive and a FatFS B: drive link
 * drivers/fs_lfs_fatfs/fs_lfs_fatfs_helpers.c instead.
 *
 * The optional A:/B: prefix is read by drivecheck(); the rest of the path
 * is resolved with getfullfilename(). FatFSFileSystem is switched to that
 * drive for the lookup and restored before return.
 */

#include <string.h>

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "hal/hal_filesystem.h"

extern int FatFSFileSystem;
extern int drivecheck(char * p, int * waste);
extern void getfullfilename(char * fname, char * q);
extern int InitSDCard(void);
extern const char * port_filesystem_prefix(int filesystem);

static int fs_stat_path(char * path, struct hal_stat * st, char * stripped, int * filesystem) {
    if (!path || !*path) return -1;
    int save_fs = FatFSFileSystem;
    int waste = 0;
    int t = drivecheck(path, &waste);
    FatFSFileSystem = t - 1;
    if (filesystem) *filesystem = FatFSFileSystem;

    char q[FF_MAX_LFN] = {0};
    getfullfilename(path + waste, q);
    if (stripped) strcpy(stripped, q);

    char prefixed[FF_MAX_LFN + 4];
    snprintf(prefixed, sizeof(prefixed), "%s%s",
             port_filesystem_prefix(FatFSFileSystem), q);

    int rc = -1;
    if (InitSDCard()) rc = hal_fs_stat(prefixed, st);
    FatFSFileSystem = save_fs;
    return rc;
}

int FileSize(char * path) {
    struct hal_stat st;
    if (fs_stat_path(path, &st, NULL, NULL) < 0) return 0;
    return (st.mode & HAL_FS_S_IFREG) ? (int)st.size : 0;
}

int ExistsFile(char * path) {
    struct hal_stat st;
    if (fs_stat_path(path, &st, NULL, NULL) < 0) return 0;
    return (st.mode & HAL_FS_S_IFREG) ? 1 : 0;
}

int ExistsDir(char * path, char * q, int * fs) {
    struct hal_stat st;
    char stripped[FF_MAX_LFN] = {0};
    int rc = fs_stat_path(path, &st, stripped, fs);
    if (q) strcpy(q, stripped);
    /* The root of a drive always exists, though not every backend can stat it. */
    if (strcmp(stripped, "/") == 0 || strcmp(stripped, "/.") == 0 || strcmp(stripped, "/..") == 0) return 1;
    if (rc < 0) return 0;
    return (st.mode & HAL_FS_S_IFDIR) ? 1 : 0;
}
